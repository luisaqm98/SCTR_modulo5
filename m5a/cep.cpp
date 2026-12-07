#include "cep.hpp"

#include "serializar.hpp"

#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#ifdef __linux__
#include <pthread.h>
#endif

namespace m5a {
using namespace m5b;
using clk = std::chrono::steady_clock;

static void nomearThread(const char* nome) {   // aparece em ps -L / top -H (RP-02)
#ifdef __linux__
    pthread_setname_np(pthread_self(), nome);
#else
    (void)nome;
#endif
}

const char* nomeEstadoCep(EstadoCep e) {
    switch (e) {
        case EstadoCep::Inicializacao: return "INICIALIZACAO";
        case EstadoCep::Operacao: return "OPERACAO";
        case EstadoCep::Degradado: return "DEGRADADO";
        case EstadoCep::Erro: return "ERRO";
        default: return "ENCERRADO";
    }
}

// ---- saídas das regras -> filas (cheia => descarta e conta; nunca bloqueia, RP-03) ----
struct Cep::SaidaAImpl : SaidaA {
    Cep& c;
    explicit SaidaAImpl(Cep& cc) : c(cc) {}
    void alarme(const MsgAlarme& m) override {
        if (!c.q3a_->push(m)) c.descQ3a_.fetch_add(1, std::memory_order_relaxed);
    }
    void evento(const EvNo& e) override {
        if (!c.q2_->push(e)) c.descQ2_.fetch_add(1, std::memory_order_relaxed);
    }
};
struct Cep::SaidaBImpl : SaidaB {
    Cep& c;
    explicit SaidaBImpl(Cep& cc) : c(cc) {}
    void alarme(const MsgAlarme& m) override {
        if (!c.q3b_->push(m)) c.descQ3b_.fetch_add(1, std::memory_order_relaxed);
    }
    void comando(const CmdA& k) override {
        if (!c.q4_->push(k)) c.descQ4_.fetch_add(1, std::memory_order_relaxed);
    }
};

Cep::Cep() {
    for (auto& h : hb_) h.store(0);
    for (auto& i : inv_) i.store(0);
    for (auto& e : enviados_) e.store(0);
    t0_ = clk::now();
}

Cep::~Cep() { encerrar(); }

void Cep::log(const char* fmt, ...) {
    std::lock_guard<std::mutex> lk(mtxLog_);
    std::printf("[%8.3f s] ", agoraUs() / 1e6);
    va_list ap;
    va_start(ap, fmt);
    std::vprintf(fmt, ap);
    va_end(ap);
    std::putchar('\n');
    std::fflush(stdout);
}

void Cep::transicao(EstadoCep novo, const char* id, const std::string& motivo) {
    const EstadoCep velho = estado_.exchange(novo);
    if (velho != novo) log("[%s] %s -> %s: %s", id, nomeEstadoCep(velho), nomeEstadoCep(novo), motivo.c_str());
}

// ---------------------------------------------------------------------------
// T01 .. T03
// ---------------------------------------------------------------------------
bool Cep::iniciar(const std::string& caminhoConfig, const std::string& caminhoCadastro, std::string& erro) {
    t0_ = clk::now();
    const int64_t ini = agoraUs();
    log("[T01] INICIALIZACAO: lendo configuração, carregando cadastro e abrindo sockets");
    auto falhar = [&](const std::string& m) {
        erro = m;
        transicao(EstadoCep::Erro, "T03", m);
        return false;
    };
    // configuração (RC-09)
    if (!caminhoConfig.empty()) {
        if (!ConfigCep::carregar(caminhoConfig, cfg_, erro)) return falhar(erro);
    }
    if (!cfg_.validar(erro)) return falhar(erro);
    // cadastro (RC-01): índices UC->Q->T->F->S e Nq; rejeita inconsistência
    if (!Topologia::carregarCSV(caminhoCadastro, topo_, erro)) return falhar("cadastro inválido: " + erro);
    for (int q = 0; q < kNumQuart; ++q)
        if (topo_.ucsNoQuarteirao(q) > kMaxUCsPorQuart)
            return falhar("cadastro inválido: quarteirão " + std::to_string(q) + " tem " +
                          std::to_string(topo_.ucsNoQuarteirao(q)) + " UCs (limite " + std::to_string(kMaxUCsPorQuart) + ")");
    log("cadastro: %u UCs, hash %s", topo_.numUCs(), Topologia::hashHex(topo_.hash()).c_str());

    // sockets
    fdRx_ = ::socket(AF_INET, SOCK_DGRAM, 0);
    fdTx_ = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fdRx_ < 0 || fdTx_ < 0) return falhar(std::string("socket: ") + std::strerror(errno));
    int buf = 32 << 20;
    ::setsockopt(fdRx_, SOL_SOCKET, SO_RCVBUF, &buf, sizeof buf);
    socklen_t len = sizeof buf;
    int efetivo = 0;
    ::getsockopt(fdRx_, SOL_SOCKET, SO_RCVBUF, &efetivo, &len);
    timeval tv{0, 50000};   // 50 ms: a T_RX acorda para checar parada e batimento
    ::setsockopt(fdRx_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(static_cast<uint16_t>(cfg_.portaRx));
    if (::bind(fdRx_, reinterpret_cast<sockaddr*>(&a), sizeof a) < 0)
        return falhar("falha de bind na porta UDP " + std::to_string(cfg_.portaRx) + ": " + std::strerror(errno));
    int sbuf = 4 << 20;
    ::setsockopt(fdTx_, SOL_SOCKET, SO_SNDBUF, &sbuf, sizeof sbuf);
    log("recepção UDP :%d (SO_RCVBUF efetivo %d KiB) -> alarmes UDP para %s", cfg_.portaRx, efetivo / 1024, cfg_.destinoM3.c_str());

    // filas, regras e threads
    q1_ = std::make_unique<FilaSpsc<PacoteTel>>(kCapQ1);
    q2_ = std::make_unique<FilaSpsc<EvNo>>(kCapQ2);
    q3a_ = std::make_unique<FilaSpsc<MsgAlarme>>(kCapQ3);
    q3b_ = std::make_unique<FilaSpsc<MsgAlarme>>(kCapQ3);
    q4_ = std::make_unique<FilaSpsc<CmdA>>(kCapQ4);
    saidaA_ = std::make_unique<SaidaAImpl>(*this);
    saidaB_ = std::make_unique<SaidaBImpl>(*this);
    const ParamsRegras p = cfg_.params();
    regraA_ = std::make_unique<RegraA>(topo_, p, *saidaA_, proxId_);
    regraB_ = std::make_unique<RegraB>(topo_, p, *saidaB_, proxId_);
    for (auto& h : hb_) h.store(agoraUs() / 1000);

    tTx_ = std::thread(&Cep::loopTx, this);
    tB_ = std::thread(&Cep::loopB, this);
    tA_ = std::thread(&Cep::loopA, this);
    tRx_ = std::thread(&Cep::loopRx, this);
    tMon_ = std::thread(&Cep::loopMon, this);

    const int64_t ms = (agoraUs() - ini) / 1000;
    transicao(EstadoCep::Operacao, "T02", "inicialização concluída em " + std::to_string(ms) + " ms" +
                                              (ms > 5000 ? " (ACIMA de 5 s)" : ""));
    return true;
}

// ---------------------------------------------------------------------------
// T07 / T08
// ---------------------------------------------------------------------------
void Cep::encerrar() {
    const EstadoCep e = estado_.load();
    if (e == EstadoCep::Encerrado) return;
    const bool porErro = (e == EstadoCep::Erro);
    if (e == EstadoCep::Inicializacao) {   // nada foi iniciado
        if (fdRx_ >= 0) ::close(fdRx_);
        if (fdTx_ >= 0) ::close(fdTx_);
        fdRx_ = fdTx_ = -1;
        estado_ = EstadoCep::Encerrado;
        return;
    }
    if (!porErro) log("[T07] encerrando: parando recepção, esvaziando filas e enviando o que resta");
    const auto prazo = clk::now() + std::chrono::seconds(2);
    pararRx_ = true;
    if (tRx_.joinable()) tRx_.join();
    if (!porErro)   // deixa T_A consumir o que já entrou
        while (q1_ && q1_->tamanho() > 0 && clk::now() < prazo) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    pararA_ = true;
    if (tA_.joinable()) tA_.join();
    pararB_ = true;
    if (tB_.joinable()) tB_.join();
    if (!porErro)   // esvazia Q3 (<= 2 s no total)
        while (((q3a_ && q3a_->tamanho() > 0) || (q3b_ && q3b_->tamanho() > 0)) && clk::now() < prazo)
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
    pararTx_ = true;
    if (tTx_.joinable()) tTx_.join();
    pararMon_ = true;
    if (tMon_.joinable()) tMon_.join();
    if (!porErro) imprimirEstatisticas();
    if (fdRx_ >= 0) ::close(fdRx_);
    if (fdTx_ >= 0) ::close(fdTx_);
    fdRx_ = fdTx_ = -1;
    transicao(EstadoCep::Encerrado, porErro ? "T08" : "T07", porErro ? "threads paradas após erro" : "log final emitido");
}

void Cep::liberarTravamento() {
    travar_ = -1;
    log("TESTE: thread liberada");
}

void Cep::injetarTravamento(const std::string& t) {
    travar_ = (t == "T_RX") ? 0 : (t == "T_A") ? 1 : (t == "T_B") ? 2 : (t == "T_TX") ? 3 : -1;
    log("TESTE: congelando %s (sem batimento)", t.c_str());
}

// ---------------------------------------------------------------------------
// T_RX: recepção em lotes, validação e parsing; push em Q1 (nunca bloqueia)
// ---------------------------------------------------------------------------
void Cep::loopRx() {
    nomearThread("T_RX");
    constexpr int kLote = 64, kTam = 512;
    std::vector<char> buf(static_cast<size_t>(kLote) * kTam);
    std::vector<mmsghdr> msgs(kLote);
    std::vector<iovec> iov(kLote);
    uint64_t ultimoSeq = 0;
    const uint32_t nUC = topo_.numUCs();
    while (!pararRx_.load(std::memory_order_acquire)) {
        if (travado(0)) { std::this_thread::sleep_for(std::chrono::milliseconds(10)); continue; }
        batimento(0);
        for (int i = 0; i < kLote; ++i) {
            iov[i].iov_base = buf.data() + static_cast<size_t>(i) * kTam;
            iov[i].iov_len = kTam;
            std::memset(&msgs[i], 0, sizeof msgs[i]);
            msgs[i].msg_hdr.msg_iov = &iov[i];
            msgs[i].msg_hdr.msg_iovlen = 1;
        }
        const int n = ::recvmmsg(fdRx_, msgs.data(), kLote, MSG_WAITFORONE, nullptr);
        if (n <= 0) continue;   // timeout de 50 ms ou EINTR
        const int64_t t0 = agoraUs();
        for (int i = 0; i < n; ++i) {
            recebidos_.fetch_add(1, std::memory_order_relaxed);
            Telemetria tel;
            ErroPacote e = ErroPacote::JsonInvalido;
            if (!(msgs[i].msg_hdr.msg_flags & MSG_TRUNC))
                e = parseTelemetria(buf.data() + static_cast<size_t>(i) * kTam, msgs[i].msg_len, nUC, tel);
            if (e != ErroPacote::Ok) {
                inv_[static_cast<int>(e)].fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            validos_.fetch_add(1, std::memory_order_relaxed);
            // lacunas de seq (seq é global do 5b e cresce de 1 em 1)
            if (tel.seq > ultimoSeq) {
                if (ultimoSeq > 0) perdasSeq_.fetch_add(tel.seq - ultimoSeq - 1, std::memory_order_relaxed);
                ultimoSeq = tel.seq;
            } else if (ultimoSeq - tel.seq > 1000000) {   // o 5b reiniciou
                ultimoSeq = tel.seq;
                reinicios_.fetch_add(1, std::memory_order_relaxed);
            } else {
                foraOrdem_.fetch_add(1, std::memory_order_relaxed);
            }
            if (!q1_->push(PacoteTel{t0, tel.uc, static_cast<uint8_t>(tel.codigo)})) descQ1_.fetch_add(1, std::memory_order_relaxed);
        }
        const int64_t durNs = (agoraUs() - t0) * 1000;
        rxTempoNs_.fetch_add(durNs, std::memory_order_relaxed);
        const int64_t custoNs = durNs / n;
        if (custoNs > rxCustoMaxNs_.load(std::memory_order_relaxed)) rxCustoMaxNs_.store(custoNs, std::memory_order_relaxed);
    }
}

// ---------------------------------------------------------------------------
// T_A: regra A.  Consome comandos de T_B e pacotes de Q1; a cada Tav expira janelas e atualiza.
// ---------------------------------------------------------------------------
void Cep::loopA() {
    nomearThread("T_A");
    const int64_t tavUs = static_cast<int64_t>(cfg_.tAvMs) * 1000;
    int64_t proxCiclo = agoraUs() + tavUs;
    CmdA cmd;
    PacoteTel pk;
    while (!pararA_.load(std::memory_order_acquire)) {
        if (travado(1)) { std::this_thread::sleep_for(std::chrono::milliseconds(10)); continue; }
        batimento(1);
        int feitos = 0;
        while (q4_->pop(cmd)) regraA_->aplicar(cmd, agoraUs());
        while (feitos < 4096 && q1_->pop(pk)) {
            regraA_->processar(pk, agoraUs());
            ++feitos;
        }
        const int64_t agora = agoraUs();
        if (agora >= proxCiclo) {
            regraA_->ciclo(agora);
            proxCiclo += tavUs;
            if (proxCiclo < agora) proxCiclo = agora + tavUs;
        }
        if (feitos == 0) std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    // drena o que restou antes de parar
    while (q1_->pop(pk)) regraA_->processar(pk, agoraUs());
    regraA_->ciclo(agoraUs());
}

// ---------------------------------------------------------------------------
// T_B: regra B, a cada Tav.  Jitter e tempo de execução são medidos (RT-04).
// ---------------------------------------------------------------------------
void Cep::loopB() {
    nomearThread("T_B");
    const int64_t tavUs = static_cast<int64_t>(cfg_.tAvMs) * 1000;
    int64_t prox = agoraUs() + tavUs;
    EvNo ev;
    auto ciclo = [&](int64_t agora) {
        while (q2_->pop(ev)) regraB_->evento(ev);
        regraB_->ciclo(agora);
    };
    while (!pararB_.load(std::memory_order_acquire)) {
        if (travado(2)) { std::this_thread::sleep_for(std::chrono::milliseconds(10)); continue; }
        batimento(2);
        const int64_t agora = agoraUs();
        if (agora < prox) {
            std::this_thread::sleep_for(std::chrono::microseconds(std::min<int64_t>(prox - agora, 5000)));
            continue;
        }
        const int64_t jitter = agora - prox;
        ciclo(agora);
        const int64_t exec = agoraUs() - agora;
        if (jitter > bJitterMaxUs_.load(std::memory_order_relaxed)) bJitterMaxUs_.store(jitter, std::memory_order_relaxed);
        if (exec > bExecMaxUs_.load(std::memory_order_relaxed)) bExecMaxUs_.store(exec, std::memory_order_relaxed);
        prox += tavUs;
        if (prox < agoraUs()) prox = agoraUs() + tavUs;
    }
    ciclo(agoraUs());   // última passada antes de parar
}

// ---------------------------------------------------------------------------
// T_TX: serializa e envia ao Módulo 3 por UDP, em lotes.  A (nível 1) antes de B para o filho
// chegar antes do pai.
// ---------------------------------------------------------------------------
void Cep::loopTx() {
    nomearThread("T_TX");
    constexpr int kLote = 64;
    std::vector<char> buf(static_cast<size_t>(kLote) * kMaxDatagrama);
    std::vector<mmsghdr> msgs(kLote);
    std::vector<iovec> iov(kLote);
    std::vector<int64_t> tEnf(kLote);
    std::vector<uint8_t> nivel(kLote);
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(static_cast<uint16_t>(cfg_.m3Porta));
    ::inet_pton(AF_INET, cfg_.m3Ip.c_str(), &dst.sin_addr);
    uint64_t seq = 0;
    MsgAlarme m;
    while (true) {
        const bool parar = pararTx_.load(std::memory_order_acquire);
        if (travado(3) && !parar) { std::this_thread::sleep_for(std::chrono::milliseconds(10)); continue; }
        batimento(3);
        int n = 0;
        while (n < kLote) {
            if (!q3a_->pop(m) && !q3b_->pop(m)) break;
            char* p = buf.data() + static_cast<size_t>(n) * kMaxDatagrama;
            const size_t len = serializarAlarme(m, seq + 1, p, kMaxDatagrama);
            if (len == 0) { errosEnvio_.fetch_add(1, std::memory_order_relaxed); continue; }   // não coube em 1.472 B
            ++seq;
            iov[n].iov_base = p;
            iov[n].iov_len = len;
            std::memset(&msgs[n], 0, sizeof msgs[n]);
            msgs[n].msg_hdr.msg_name = &dst;
            msgs[n].msg_hdr.msg_namelen = sizeof dst;
            msgs[n].msg_hdr.msg_iov = &iov[n];
            msgs[n].msg_hdr.msg_iovlen = 1;
            tEnf[n] = m.tEnfUs;
            nivel[n] = m.nivel;
            ++n;
        }
        if (n == 0) {
            if (parar) break;
            std::this_thread::sleep_for(std::chrono::microseconds(200));
            continue;
        }
        int ok = 0, tent = 0;
        while (ok < n) {
            const int r = ::sendmmsg(fdTx_, msgs.data() + ok, static_cast<unsigned>(n - ok), 0);
            if (r < 0) {
                if (errno == EINTR) continue;
                if ((errno == EAGAIN || errno == ENOBUFS) && ++tent < 50) { std::this_thread::sleep_for(std::chrono::microseconds(200)); continue; }
                break;
            }
            ok += r;
        }
        const int64_t fim = agoraUs();
        for (int i = 0; i < n; ++i) {   // RT-05: enfileiramento -> envio
            const int64_t lat = fim - tEnf[i];
            if (lat > txMaxUs_.load(std::memory_order_relaxed)) txMaxUs_.store(lat, std::memory_order_relaxed);
            if (i < ok) {
                enviados_[0].fetch_add(1, std::memory_order_relaxed);
                enviados_[nivel[i]].fetch_add(1, std::memory_order_relaxed);
            }
        }
        if (ok < n) errosEnvio_.fetch_add(static_cast<uint64_t>(n - ok), std::memory_order_relaxed);
    }
}

// ---------------------------------------------------------------------------
// T_MON: watchdog (T06), DEGRADADO (T04/T05) e log periódico (RC-10)
// ---------------------------------------------------------------------------
void Cep::loopMon() {
    nomearThread("T_MON");
    int64_t proxLog = agoraUs() + 10'000'000;
    int64_t baixoDesde = -1;
    uint64_t descVisto = 0;
    static const char* nomes[4] = {"T_RX", "T_A", "T_B", "T_TX"};
    while (!pararMon_.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        const int64_t agora = agoraUs();
        const EstadoCep est = estado_.load();
        if (est == EstadoCep::Erro || est == EstadoCep::Encerrado) continue;

        // T06: thread sem batimento por mais de 2 s
        for (int i = 0; i < 4; ++i) {
            const int64_t idade = agora / 1000 - hb_[i].load(std::memory_order_relaxed);
            if (idade > 2000 && !pararRx_.load()) {
                transicao(EstadoCep::Erro, "T06", std::string(nomes[i]) + " sem batimento há " + std::to_string(idade) + " ms");
                break;
            }
        }
        if (estado_.load() == EstadoCep::Erro) continue;

        // T04 / T05: ocupação de Q1 e descartes
        const size_t ocup = q1_->tamanho();
        if (ocup > ocupMaxQ1_.load(std::memory_order_relaxed)) ocupMaxQ1_.store(ocup, std::memory_order_relaxed);
        const uint64_t desc = descQ1_.load(std::memory_order_relaxed);
        const bool alto = ocup >= q1_->capacidade() * 8 / 10 || desc > descVisto;
        descVisto = desc;
        if (est == EstadoCep::Operacao && alto) {
            transicao(EstadoCep::Degradado, "T04", "Q1 com " + std::to_string(100 * ocup / q1_->capacidade()) + "% ou descartes (" + std::to_string(desc) + ")");
            baixoDesde = -1;
        } else if (est == EstadoCep::Degradado) {
            if (ocup < q1_->capacidade() * 2 / 10 && !alto) {
                if (baixoDesde < 0) baixoDesde = agora;
                if (agora - baixoDesde >= 5'000'000) { transicao(EstadoCep::Operacao, "T05", "Q1 < 20% por 5 s"); baixoDesde = -1; }
            } else {
                baixoDesde = -1;
            }
        }

        if (agora >= proxLog) { imprimirEstatisticas(); proxLog += 10'000'000; }
    }
}

EstatCep Cep::estatisticas() const {
    EstatCep s;
    s.recebidos = recebidos_.load();
    s.validos = validos_.load();
    for (int i = 0; i < kNumErrosPacote; ++i) s.invalidos[i] = inv_[i].load();
    s.perdasSeq = perdasSeq_.load();
    s.foraOrdem = foraOrdem_.load();
    s.reinicios = reinicios_.load();
    s.descQ1 = descQ1_.load();
    s.descQ2 = descQ2_.load();
    s.descQ3a = descQ3a_.load();
    s.descQ3b = descQ3b_.load();
    s.descQ4 = descQ4_.load();
    for (int i = 0; i < 5; ++i) s.enviados[i] = enviados_[i].load();
    s.errosEnvio = errosEnvio_.load();
    s.ocupMaxQ1 = q1_ ? static_cast<double>(ocupMaxQ1_.load()) / static_cast<double>(q1_->capacidade()) : 0;
    s.latAmaxUs = regraA_ ? regraA_->maxLatenciaUs() : 0;
    s.latBmaxUs = regraB_ ? regraB_->maxLatenciaUs() : 0;
    s.txMaxUs = txMaxUs_.load();
    s.bExecMaxUs = bExecMaxUs_.load();
    s.bJitterMaxUs = bJitterMaxUs_.load();
    s.rxCustoMaxNs = rxCustoMaxNs_.load();
    s.rxCustoMedNs = s.recebidos ? rxTempoNs_.load() / static_cast<int64_t>(s.recebidos) : 0;
    return s;
}

void Cep::imprimirEstatisticas() {
    const EstatCep s = estatisticas();
    log("estado=%s rx=%llu ok=%llu inval[json=%llu campo=%llu uc=%llu cod=%llu tipo=%llu] perdasSeq=%llu foraOrdem=%llu",
        nomeEstadoCep(estado_.load()), (unsigned long long)s.recebidos, (unsigned long long)s.validos,
        (unsigned long long)s.invalidos[1], (unsigned long long)s.invalidos[2], (unsigned long long)s.invalidos[3],
        (unsigned long long)s.invalidos[4], (unsigned long long)s.invalidos[5], (unsigned long long)s.perdasSeq,
        (unsigned long long)s.foraOrdem);
    log("filas: Q1 max=%.1f%% descartes[Q1=%llu Q2=%llu Q3a=%llu Q3b=%llu Q4=%llu]  alarmes enviados: N1=%llu N2=%llu N3=%llu N4=%llu (erros=%llu)",
        100.0 * s.ocupMaxQ1, (unsigned long long)s.descQ1, (unsigned long long)s.descQ2, (unsigned long long)s.descQ3a,
        (unsigned long long)s.descQ3b, (unsigned long long)s.descQ4, (unsigned long long)s.enviados[1],
        (unsigned long long)s.enviados[2], (unsigned long long)s.enviados[3], (unsigned long long)s.enviados[4],
        (unsigned long long)s.errosEnvio);
    log("latências máx: regraA=%.3f ms (RT-02<=100) regraB=%.3f ms (RT-03<=700) T_TX=%.3f ms (RT-05<=20) | T_B exec=%.3f ms jitter=%.3f ms (RT-04<=50) | T_RX: %lld ns/pkt médio, %lld ns/pkt no pior lote",
        s.latAmaxUs / 1000.0, s.latBmaxUs / 1000.0, s.txMaxUs / 1000.0, s.bExecMaxUs / 1000.0, s.bJitterMaxUs / 1000.0,
        (long long)s.rxCustoMedNs, (long long)s.rxCustoMaxNs);
}

}  // namespace m5a

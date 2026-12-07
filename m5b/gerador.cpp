#include "gerador.hpp"

#include "numfmt.hpp"

#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#ifdef __linux__
#include <pthread.h>
#endif

namespace m5b {

const char* nomeEstado(EstadoGerador e) {
    switch (e) {
        case EstadoGerador::Inicializacao: return "INICIALIZACAO";
        case EstadoGerador::Emissao: return "EMISSAO";
        case EstadoGerador::Encerrado: return "ENCERRADO";
        default: return "ERRO";
    }
}

// ---- Lote de datagramas e socket UDP ---------------------------------------
struct Lote {
    static constexpr int kMax = 512;   // datagramas por chamada de envio
    static constexpr int kTam = 160;   // bytes por datagrama (pacote ~110 B)
    char buf[kMax][kTam];
    uint16_t len[kMax];
    int n = 0;
};

struct UdpSock {
    int fd = -1;
    sockaddr_in dst{};

    ~UdpSock() { if (fd >= 0) ::close(fd); }

    bool abrir(const std::string& ip, uint16_t porta, std::string& erro) {
        fd = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (fd < 0) { erro = std::string("socket: ") + std::strerror(errno); return false; }
        int buf = 4 << 20;
        ::setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &buf, sizeof buf);
        dst.sin_family = AF_INET;
        dst.sin_port = htons(porta);
        if (::inet_pton(AF_INET, ip.c_str(), &dst.sin_addr) != 1) {
            erro = "endereço IPv4 inválido: " + ip;
            return false;
        }
        return true;
    }

    // Socket NÃO conectado: assim um 5a ausente não gera ECONNREFUSED nos envios.
    // Devolve quantos datagramas falharam.
    int enviar(const Lote& l) {
#ifdef __linux__
        mmsghdr msgs[Lote::kMax];
        iovec iov[Lote::kMax];
        for (int i = 0; i < l.n; ++i) {
            iov[i].iov_base = const_cast<char*>(l.buf[i]);
            iov[i].iov_len = l.len[i];
            std::memset(&msgs[i], 0, sizeof msgs[i]);
            msgs[i].msg_hdr.msg_name = &dst;
            msgs[i].msg_hdr.msg_namelen = sizeof dst;
            msgs[i].msg_hdr.msg_iov = &iov[i];
            msgs[i].msg_hdr.msg_iovlen = 1;
        }
        int ok = 0, tent = 0;
        while (ok < l.n) {
            const int r = ::sendmmsg(fd, msgs + ok, static_cast<unsigned>(l.n - ok), 0);
            if (r < 0) {
                if (errno == EINTR) continue;
                if ((errno == EAGAIN || errno == ENOBUFS) && ++tent < 50) { ::usleep(200); continue; }
                break;
            }
            ok += r;
        }
        return l.n - ok;
#else
        int falhas = 0;
        for (int i = 0; i < l.n; ++i)
            if (::sendto(fd, l.buf[i], l.len[i], 0, reinterpret_cast<const sockaddr*>(&dst),
                         sizeof dst) < 0)
                ++falhas;
        return falhas;
#endif
    }
};

namespace {
inline uint32_t xs(uint32_t& s) {   // xorshift32: rápido e determinístico
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return s;
}
inline double u01(uint32_t& s) { return (xs(s) + 0.5) / 4294967296.0; }
}  // namespace

Gerador::Gerador(const Topologia& topo, ConfigGerador cfg) : topo_(topo), cfg_(std::move(cfg)) {}

Gerador::~Gerador() { parar(); }

bool Gerador::iniciar(std::string& erro) {
    if (estado_.load() != EstadoGerador::Inicializacao) { erro = "gerador já foi iniciado"; return false; }
    auto falhar = [&](const std::string& m) { erro = m; estado_ = EstadoGerador::Erro; return false; };
    if (cfg_.periodoS < 1 || cfg_.dispersaoS < 0 || cfg_.pRuido < 0 || cfg_.pRuido > 1)
        return falhar("parâmetros inválidos (período, dispersão ou ruído)");

    sock_ = std::make_unique<UdpSock>();
    if (!sock_->abrir(cfg_.destinoIp, cfg_.destinoPorta, erro)) return falhar(erro);
    arqVerdade_ = std::fopen((cfg_.dirSaida + "/verdade_terreno.jsonl").c_str(), "w");
    arqRuido_ = std::fopen((cfg_.dirSaida + "/verdade_ruido.jsonl").c_str(), "w");
    if (!arqVerdade_ || !arqRuido_) return falhar("não foi possível criar os arquivos de verdade-terreno em '" + cfg_.dirSaida + "'");

    estadoEv_ = std::make_unique<EstadoEventos>(topo_.numUCs());
    roda_ = std::make_unique<RodaPeriodica>(topo_.numUCs(), cfg_.periodoS * 1000, cfg_.semente);
    lote_ = std::make_unique<Lote>();
    rngTel_ = (cfg_.semente * 2654435761u) | 1u;
    rngRuido_ = (cfg_.semente ^ 0x9E3779B9u) | 1u;

    t0_ = std::chrono::steady_clock::now();
    prevT_ = t0_;
    parar_ = false;
    estado_ = EstadoGerador::Emissao;
    thread_ = std::thread(&Gerador::loop, this);
    return true;
}

void Gerador::parar() {
    if (thread_.joinable()) {
        parar_.store(true, std::memory_order_release);
        thread_.join();
    }
    {
        std::lock_guard<std::mutex> lk(mtxArq_);
        if (arqVerdade_) { std::fclose(arqVerdade_); arqVerdade_ = nullptr; }
        if (arqRuido_) { std::fclose(arqRuido_); arqRuido_ = nullptr; }
    }
    sock_.reset();
    if (estado_.load() == EstadoGerador::Emissao) estado_ = EstadoGerador::Encerrado;
}

int64_t Gerador::agoraMs() const {
    if (estado_.load() == EstadoGerador::Inicializacao) return 0;
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0_).count();
}

// ---------------------------------------------------------------------------
// Thread T_GER
// ---------------------------------------------------------------------------
void Gerador::loop() {
#ifdef __linux__
    pthread_setname_np(pthread_self(), "T_GER");
#endif
    using clk = std::chrono::steady_clock;
    using std::chrono::milliseconds;
    int64_t prox = 0;
    while (!parar_.load(std::memory_order_acquire)) {
        const int64_t agora = std::chrono::duration_cast<milliseconds>(clk::now() - t0_).count();
        if (cmdPend_.load(std::memory_order_acquire)) drenar(agora);
        while (prox <= agora) {
            const uint64_t antes = locPeriodicos_ + locImediatos_;
            processarTick(prox, agora);
            enviarLote();
            const uint64_t emitidos = locPeriodicos_ + locImediatos_ - antes;
            if (emitidos > 0) {   // atraso = envio concluído - instante agendado (RT-07)
                const int64_t us = std::chrono::duration_cast<std::chrono::microseconds>(
                                       clk::now() - (t0_ + milliseconds(prox))).count();
                if (us > atrasoMaxUs_.load(std::memory_order_relaxed))
                    atrasoMaxUs_.store(us, std::memory_order_relaxed);
                if (us > 10000) nAtrasados_.fetch_add(emitidos, std::memory_order_relaxed);
            }
            ++prox;
        }
        nPeriodicos_.store(locPeriodicos_, std::memory_order_relaxed);
        nImediatos_.store(locImediatos_, std::memory_order_relaxed);
        nRuido_.store(locRuido_, std::memory_order_relaxed);
        std::this_thread::sleep_until(t0_ + milliseconds(prox));
    }
    enviarLote();
}

void Gerador::drenar(int64_t agoraMs) {
    std::vector<Comando> cmds;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        cmds.swap(fila_);
        cmdPend_.store(false, std::memory_order_release);
    }
    for (Comando& c : cmds) {
        if (c.criar) estadoEv_->aplicar(std::move(c.ev));
        else estadoEv_->remover(c.id);
        c.job.t0Ms = agoraMs;
        jobs_.push_back(std::move(c.job));
    }
}

void Gerador::processarTick(int64_t tick, int64_t agoraMs) {
    // 1) pacotes periódicos (fase própria de cada UC)
    const int slot = static_cast<int>(tick % roda_->periodoMs());
    for (const uint32_t* p = roda_->inicio(slot); p != roda_->fim(slot); ++p) {
        const uint32_t uc = *p;
        uint8_t cod = estadoEv_->codigo(uc);
        if (cfg_.pRuido > 0 && cod == 0 && u01(rngRuido_) < cfg_.pRuido) {   // ruído isolado (RG-07)
            cod = static_cast<uint8_t>(1 + xs(rngRuido_) % 255);
            ++locRuido_;
            std::fprintf(arqRuido_, "{\"tMs\":%lld,\"idUC\":%u,\"codigo\":%u}\n",
                         static_cast<long long>(agoraMs), uc, cod);
        }
        emitir(uc, cod, agoraMs);
        ++locPeriodicos_;
    }
    // 2) pacotes imediatos dispersos em [0, Tdisp] após criar/apagar um evento (RG-05)
    for (size_t j = 0; j < jobs_.size();) {
        JobImediato& jb = jobs_[j];
        const int64_t k = tick - jb.t0Ms;
        if (k >= 0) {
            const int ate = static_cast<int>(std::min<int64_t>(k, jb.dispMs));
            while (jb.proximo <= ate) {
                for (uint32_t i = jb.desl[jb.proximo]; i < jb.desl[jb.proximo + 1]; ++i) {
                    const uint32_t uc = jb.ucs[i];
                    emitir(uc, estadoEv_->codigo(uc), agoraMs);   // código vigente agora
                    ++locImediatos_;
                }
                ++jb.proximo;
            }
        }
        if (jb.proximo > jb.dispMs) {
            jobs_[j] = std::move(jobs_.back());
            jobs_.pop_back();
        } else {
            ++j;
        }
    }
}

void Gerador::emitir(uint32_t uc, uint8_t cod, int64_t tsMs) {
    if (lote_->n == Lote::kMax) enviarLote();
    double v = 0.0;   // queda de energia => 0 V
    switch (cod) {
        case 0: v = 220.0; break;
        case 1: v = 0.0; break;
        case 2: v = 170.0; break;
        case 3: v = 250.0; break;
        default: v = 220.0; break;
    }
    if (v > 0) v += (static_cast<int>(xs(rngTel_) % 21) - 10) * 0.1;
    const int i = lote_->n;
    char* const b = lote_->buf[i];
    int len = std::snprintf(
        b, Lote::kTam,
        "{\"versao\":1,\"tipo\":\"TELEMETRIA\",\"idUC\":%u,\"seq\":%llu,\"tsMs\":%lld,\"codigoEvento\":%u,\"tensaoV\":",
        uc, static_cast<unsigned long long>(++seq_), static_cast<long long>(tsMs), cod);
    // tensaoV com ponto decimal em qualquer locale (snprintf("%.1f") gera vírgula em pt_BR)
    const int nv = m5::fmtFixo(b + len, Lote::kTam - len - 2, v, 1);
    len += nv < 0 ? 1 : nv;
    if (nv < 0) b[len - 1] = '0';
    b[len++] = '}';
    lote_->len[i] = static_cast<uint16_t>(len);
    ++lote_->n;
}

void Gerador::enviarLote() {
    if (!lote_ || lote_->n == 0) return;
    const int falhas = sock_->enviar(*lote_);
    nPacotes_.fetch_add(static_cast<uint64_t>(lote_->n - falhas), std::memory_order_relaxed);
    if (falhas) nErros_.fetch_add(static_cast<uint64_t>(falhas), std::memory_order_relaxed);
    lote_->n = 0;
}

// ---------------------------------------------------------------------------
// API de eventos (qualquer thread)
// ---------------------------------------------------------------------------
uint32_t Gerador::criarEventoCirculo(int codigo, double x, double y, double raio, double p,
                                     std::string& erro) {
    if (raio < 50.0) { erro = "raio mínimo de 50 m"; return 0; }
    if (x < 0 || x > kLarguraM || y < 0 || y > kAlturaM) { erro = "centro fora da cidade (20000 x 15000 m)"; return 0; }
    char d[96];
    std::snprintf(d, sizeof d, "círculo (%.0f; %.0f) r=%.0f m", x, y, raio);
    return criarComUCs(codigo, d, ucsNoCirculo(topo_, x, y, raio), p, erro);
}

uint32_t Gerador::criarEventoQuarteiroes(int codigo, const std::vector<uint16_t>& qs, double p,
                                         const std::string& descricao, std::string& erro) {
    if (qs.empty()) { erro = "nenhum quarteirão selecionado"; return 0; }
    return criarComUCs(codigo, descricao, ucsNosQuarteiroes(topo_, qs), p, erro);
}

uint32_t Gerador::criarComUCs(int codigo, const std::string& desc, ListaUCs ucs, double p,
                              std::string& erro) {
    if (estado_.load() != EstadoGerador::Emissao) { erro = "inicie a emissão antes de criar eventos"; return 0; }
    if (codigo < 1 || codigo > 255) { erro = "código de evento deve estar entre 1 e 255"; return 0; }
    if (!(p > 0.0 && p <= 1.0)) { erro = "probabilidade de afetação deve estar em (0, 1]"; return 0; }
    uint32_t id;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (static_cast<int>(registro_.size()) + reservados_ >= cfg_.maxEventos) {
            erro = "limite de eventos simultâneos atingido";
            return 0;
        }
        id = proxId_++;
        ++reservados_;
    }
    const int64_t tMs = agoraMs();
    std::mt19937 rng(cfg_.semente ^ (id * 2654435761u));
    ucs = amostrarUCs(ucs, p, rng);
    if (ucs.empty()) {
        std::lock_guard<std::mutex> lk(mtx_);
        --reservados_;
        erro = "a área não contém UCs (ou nenhuma foi sorteada)";
        return 0;
    }
    JobImediato job = montarJobImediato(ucs, cfg_.dispersaoS * 1000, cfg_.semente + id * 40503u + 1);
    EventoAtivo ev = montarEvento(id, static_cast<uint8_t>(codigo), tMs, desc, std::move(ucs), topo_.numUCs());

    // verdade-terreno (RG-06): UCs efetivamente afetadas
    std::string linha;
    linha.reserve(ev.ucs->size() * 7 + 256);
    char cab[256], probTxt[32];
    const int np = m5::fmtFixo(probTxt, sizeof probTxt - 1, p, 4);
    if (np < 0) std::strcpy(probTxt, "1.0000"); else probTxt[np] = 0;
    std::snprintf(cab, sizeof cab,
                  "{\"evento\":%u,\"acao\":\"CRIAR\",\"codigo\":%d,\"tMs\":%lld,\"prob\":%s,\"nUCs\":%zu,\"descricao\":\"",
                  id, codigo, static_cast<long long>(tMs), probTxt, ev.ucs->size());
    linha += cab;
    for (char c : desc) linha += (c == '"' || c == '\\' || static_cast<unsigned char>(c) < 32) ? ' ' : c;
    linha += "\",\"ucs\":[";
    bool primeiro = true;
    char num[16];
    for (uint32_t u : *ev.ucs) {
        const int n = std::snprintf(num, sizeof num, primeiro ? "%u" : ",%u", u);
        linha.append(num, static_cast<size_t>(n));
        primeiro = false;
    }
    linha += "]}\n";
    escreverVerdade(linha);

    Reg reg;
    reg.info = {id, static_cast<uint8_t>(codigo), static_cast<uint32_t>(ev.ucs->size()), tMs, desc};
    reg.ucs = ev.ucs;
    Comando c;
    c.criar = true;
    c.id = id;
    c.ev = std::move(ev);
    c.job = std::move(job);
    {
        std::lock_guard<std::mutex> lk(mtx_);
        --reservados_;
        registro_.push_back(std::move(reg));
        fila_.push_back(std::move(c));
        cmdPend_.store(true, std::memory_order_release);
        versao_.fetch_add(1);
    }
    return id;
}

bool Gerador::apagarEvento(uint32_t id, std::string& erro) {
    if (estado_.load() != EstadoGerador::Emissao) { erro = "gerador não está em emissão"; return false; }
    std::shared_ptr<const ListaUCs> ucs;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        auto it = std::find_if(registro_.begin(), registro_.end(),
                               [id](const Reg& r) { return r.info.id == id; });
        if (it == registro_.end()) { erro = "evento " + std::to_string(id) + " inexistente"; return false; }
        ucs = it->ucs;
        registro_.erase(it);
        versao_.fetch_add(1);
    }
    const int64_t tMs = agoraMs();
    Comando c;
    c.criar = false;
    c.id = id;
    c.job = montarJobImediato(*ucs, cfg_.dispersaoS * 1000, cfg_.semente + id * 40503u + 2);
    char l[96];
    std::snprintf(l, sizeof l, "{\"evento\":%u,\"acao\":\"APAGAR\",\"tMs\":%lld}\n", id, static_cast<long long>(tMs));
    escreverVerdade(l);
    {
        std::lock_guard<std::mutex> lk(mtx_);
        fila_.push_back(std::move(c));
        cmdPend_.store(true, std::memory_order_release);
    }
    return true;
}

void Gerador::escreverVerdade(const std::string& linha) {
    std::lock_guard<std::mutex> lk(mtxArq_);
    if (arqVerdade_) { std::fputs(linha.c_str(), arqVerdade_); std::fflush(arqVerdade_); }
}

std::vector<InfoEvento> Gerador::listar() const {
    std::lock_guard<std::mutex> lk(mtx_);
    std::vector<InfoEvento> out;
    out.reserve(registro_.size());
    for (const Reg& r : registro_) out.push_back(r.info);
    return out;
}

EstatGerador Gerador::estatisticas() const {
    EstatGerador e;
    e.pacotes = nPacotes_.load(std::memory_order_relaxed);
    e.periodicos = nPeriodicos_.load(std::memory_order_relaxed);
    e.imediatos = nImediatos_.load(std::memory_order_relaxed);
    e.ruido = nRuido_.load(std::memory_order_relaxed);
    e.errosEnvio = nErros_.load(std::memory_order_relaxed);
    e.atrasoMaxMs = atrasoMaxUs_.load(std::memory_order_relaxed) / 1000.0;
    e.fracAtrasoAcima10ms = e.pacotes ? static_cast<double>(nAtrasados_.load(std::memory_order_relaxed)) / e.pacotes : 0.0;
    {
        std::lock_guard<std::mutex> lk(mtxStat_);
        const auto agora = std::chrono::steady_clock::now();
        const double dt = std::chrono::duration<double>(agora - prevT_).count();
        if (dt >= 0.25) {
            taxa_ = static_cast<double>(e.pacotes - prevPac_) / dt;
            prevPac_ = e.pacotes;
            prevT_ = agora;
        }
        e.taxaPktS = taxa_;
    }
    {
        std::lock_guard<std::mutex> lk(mtx_);
        e.eventosAtivos = static_cast<int>(registro_.size());
    }
    return e;
}

}  // namespace m5b

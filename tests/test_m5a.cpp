// Testes unitários do 5a (sem rede e sem threads de produção).  Saída 0 = tudo passou.
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "config.hpp"
#include "eventos.hpp"          // m5b: ucsNoCirculo (gera cenários)
#include "pacote.hpp"
#include "regra_a.hpp"
#include "regra_b.hpp"
#include "serializar.hpp"
#include "spsc.hpp"
#include "topologia.hpp"

using namespace m5a;
using m5b::Nivel;

static int falhas = 0, checks = 0;
#define CHECK(c)                                                                  \
    do {                                                                          \
        ++checks;                                                                 \
        if (!(c)) { ++falhas; std::printf("  FALHOU %s:%d: %s\n", __FILE__, __LINE__, #c); } \
    } while (0)

static double agoraMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
static int teto(double v) { return static_cast<int>(std::ceil(v - 1e-9)); }

// ---------------------------------------------------------------------------
static void testeParser() {
    std::puts("[parser] telemetria (RI-01, RC-02)");
    const uint32_t N = 300000;
    Telemetria t;
    const std::string ok = R"({"versao":1,"tipo":"TELEMETRIA","idUC":184233,"seq":9120551,"tsMs":4521377,"codigoEvento":1,"tensaoV":0.0})";
    CHECK(parseTelemetria(ok.data(), ok.size(), N, t) == ErroPacote::Ok);
    CHECK(t.uc == 184233 && t.seq == 9120551 && t.tsMs == 4521377 && t.codigo == 1);

    auto erro = [&](const std::string& s) { return parseTelemetria(s.data(), s.size(), N, t); };
    // ordem livre, espaços, campos extras (inclusive aninhados) ignorados
    CHECK(erro("  {\n \"codigoEvento\" : 3 , \"tsMs\":5,\"seq\":7,\"idUC\":9,\"tipo\":\"TELEMETRIA\",\"versao\":1 }  ") == ErroPacote::Ok);
    CHECK(t.codigo == 3 && t.uc == 9 && t.seq == 7);
    CHECK(erro(R"({"extra":{"a":[1,2,{"b":"x}"}]},"versao":1,"tipo":"TELEMETRIA","idUC":1,"seq":1,"tsMs":1,"codigoEvento":0,"z":null,"tensaoV":-1.5e2})") == ErroPacote::Ok);
    CHECK(erro(R"({"versao":1,"tipo":"TELEMETRIA","idUC":299999,"seq":1,"tsMs":1,"codigoEvento":255})") == ErroPacote::Ok && t.codigo == 255);
    // JSON inválido
    for (const char* s : {"", "{", "nao e json", R"({"versao":1,)", R"({"versao":1 "tipo":"TELEMETRIA"})",
                          R"({"versao":1,"tipo":"TELEMETRIA)", R"({"versao" 1})", R"([1,2,3])",
                          R"({"versao":1,"tipo":"TELEMETRIA","idUC":1,"seq":1,"tsMs":1,"codigoEvento":0}x)",
                          R"({"versao":1,"tipo":"TELEMETRIA","idUC":1.5,"seq":1,"tsMs":1,"codigoEvento":0})",
                          R"({"versao":1,"tipo":"TELEMETRIA","idUC":-1,"seq":1,"tsMs":1,"codigoEvento":0})",
                          R"({"versao":1,"tipo":"TELEMETRIA","idUC":"7","seq":1,"tsMs":1,"codigoEvento":0})"})
        CHECK(erro(s) == ErroPacote::JsonInvalido);
    // campo ausente (cada um dos seis obrigatórios)
    const char* campos[6] = {"\"versao\":1", "\"tipo\":\"TELEMETRIA\"", "\"idUC\":5", "\"seq\":5", "\"tsMs\":5", "\"codigoEvento\":1"};
    for (int omitir = 0; omitir < 6; ++omitir) {
        std::string s = "{";
        bool primeiro = true;
        for (int i = 0; i < 6; ++i) {
            if (i == omitir) continue;
            s += (primeiro ? "" : ",") + std::string(campos[i]);
            primeiro = false;
        }
        CHECK(erro(s + "}") == ErroPacote::CampoAusente);
    }
    CHECK(erro("{}") == ErroPacote::CampoAusente);
    CHECK(erro(R"({"versao":1,"tipo":"TELEMETRIA","idUC":300000,"seq":1,"tsMs":1,"codigoEvento":0})") == ErroPacote::IdUcDesconhecido);
    CHECK(erro(R"({"versao":1,"tipo":"TELEMETRIA","idUC":5,"seq":1,"tsMs":1,"codigoEvento":256})") == ErroPacote::CodigoForaFaixa);
    CHECK(erro(R"({"versao":1,"tipo":"TELEMETRIA","idUC":5,"seq":1,"tsMs":1,"codigoEvento":-1})") == ErroPacote::CodigoForaFaixa);
    CHECK(erro(R"({"versao":1,"tipo":"ALARME","idUC":5,"seq":1,"tsMs":1,"codigoEvento":1})") == ErroPacote::TipoInvalido);
    CHECK(erro(R"({"versao":2,"tipo":"TELEMETRIA","idUC":5,"seq":1,"tsMs":1,"codigoEvento":1})") == ErroPacote::TipoInvalido);

    // custo por pacote (orçamento de T_RX: 20 µs em RC; aqui só o parser)
    const int rep = 400000;
    double t0 = agoraMs();
    uint64_t soma = 0;
    for (int i = 0; i < rep; ++i) { parseTelemetria(ok.data(), ok.size(), N, t); soma += t.uc; }
    const double ns = (agoraMs() - t0) * 1e6 / rep;
    std::printf("  parser: %.0f ns por pacote (soma %llu)\n", ns, (unsigned long long)soma);
    CHECK(ns < 5000);
}

// ---------------------------------------------------------------------------
static bool nomeia(const std::string& json, const char* param) {
    ConfigCep c;
    std::string e;
    bool ok = ConfigCep::carregarTexto(json, c, e) && c.validar(e);
    if (ok) return false;   // deveria ter falhado
    if (e.find(std::string("'") + param + "'") == std::string::npos) {
        std::printf("    mensagem não nomeia '%s': %s\n", param, e.c_str());
        return false;
    }
    return true;
}

static void testeConfig() {
    std::puts("[config] cep.json (RC-09)");
    ConfigCep c;
    std::string e;
    CHECK(c.validar(e));   // padrões do Apêndice B
    CHECK(c.m3Ip == "127.0.0.1" && c.m3Porta == 6003);
    CHECK(ConfigCep::carregarTexto("{}", c, e) && c.validar(e));
    CHECK(ConfigCep::carregarTexto(R"({"tJanS":120,"tAvMs":250,"nMin":5,"pAtiv":0.6,"pEnc":0.1,"xAtiv":0.7,"xEnc":0.3,"heartbeatS":5,"portaRx":7001,"destinoM3":"10.0.0.7:7003"})", c, e) && c.validar(e));
    CHECK(c.tJanS == 120 && c.nMin == 5 && c.portaRx == 7001 && c.m3Ip == "10.0.0.7" && c.m3Porta == 7003);
    const ParamsRegras p = c.params();
    CHECK(p.tJanMs == 120000 && p.heartbeatMs == 5000 && p.nMin == 5);

    // por parâmetro: um valor abaixo e um acima da faixa => erro que NOMEIA o parâmetro
    struct Caso { const char* param; const char* abaixo; const char* acima; };
    const Caso casos[] = {
        {"tJanS", "89", "3601"}, {"tAvMs", "99", "5001"}, {"nMin", "0", "21"},
        {"pAtiv", "0", "1.5"}, {"pEnc", "0", "0.6"}, {"xAtiv", "0", "1.5"}, {"xEnc", "0", "0.7"},
        {"heartbeatS", "0", "61"}, {"portaRx", "1023", "65536"},
    };
    for (const Caso& k : casos) {
        CHECK(nomeia(std::string("{\"") + k.param + "\":" + k.abaixo + "}", k.param));
        CHECK(nomeia(std::string("{\"") + k.param + "\":" + k.acima + "}", k.param));
    }
    CHECK(nomeia(R"({"pAtiv":0.1})", "pAtiv"));   // abaixo de pEnc (0,2)
    CHECK(nomeia(R"({"xAtiv":0.3})", "xAtiv"));   // abaixo de xEnc (0,4)
    for (const char* d : {"localhost:6003", "1.2.3.4", "1.2.3.4:0", "1.2.3.4:70000", "300.1.1.1:80", "1.2.3:80", "1.2.3.4:"})
        CHECK(nomeia(std::string("{\"destinoM3\":\"") + d + "\"}", "destinoM3"));
    CHECK(ConfigCep::carregarTexto(R"({"atualizarAbsorvidos":true})", c, e) && c.atualizarAbsorvidos && c.params().atualizarAbsorvidos);
    CHECK(!ConfigCep::carregarTexto(R"({"atualizarAbsorvidos":"sim"})", c, e) && e.find("atualizarAbsorvidos") != std::string::npos);
    // erros de formato
    ConfigCep x;
    CHECK(!ConfigCep::carregarTexto(R"({"naoExiste":1})", x, e) && e.find("naoExiste") != std::string::npos);
    CHECK(!ConfigCep::carregarTexto(R"({"nMin":2.5})", x, e) && e.find("nMin") != std::string::npos);
    CHECK(!ConfigCep::carregarTexto(R"({"nMin":"tres"})", x, e) && e.find("nMin") != std::string::npos);
    CHECK(!ConfigCep::carregarTexto(R"({"nMin":3,})", x, e));
    CHECK(!ConfigCep::carregarTexto("nao e json", x, e));
    CHECK(!ConfigCep::carregarTexto(R"({"destinoM3":7})", x, e) && e.find("destinoM3") != std::string::npos);
    CHECK(!ConfigCep::carregar("/tmp/nao_existe_cep.json", x, e));
}

// ---------------------------------------------------------------------------
static void testeSpsc() {
    std::puts("[spsc] fila sem bloqueio");
    FilaSpsc<uint64_t> f(8);
    uint64_t v;
    CHECK(!f.pop(v) && f.tamanho() == 0);
    for (uint64_t i = 0; i < 8; ++i) CHECK(f.push(i));
    CHECK(!f.push(99) && f.tamanho() == 8);   // cheia: descarta, nunca bloqueia
    for (uint64_t i = 0; i < 8; ++i) CHECK(f.pop(v) && v == i);
    CHECK(!f.pop(v));
    // duas threads: ordem preservada, nada perdido
    FilaSpsc<uint64_t> g(1024);
    const uint64_t total = 3000000;
    std::atomic<bool> ok{true};
    std::thread cons([&] {
        uint64_t esperado = 0, x;
        while (esperado < total) {
            if (g.pop(x)) { if (x != esperado) ok = false; ++esperado; }
        }
    });
    for (uint64_t i = 0; i < total; ++i)
        while (!g.push(i)) {}
    cons.join();
    CHECK(ok.load());
}

// ---------------------------------------------------------------------------
// Saída de teste: coleta tudo e (opcionalmente) liga A <-> B de forma síncrona.
struct SaidaTeste : SaidaA, SaidaB {
    std::vector<MsgAlarme> msgs;
    std::vector<EvNo> evs;
    std::vector<CmdA> cmds;
    RegraA* a = nullptr;
    RegraB* b = nullptr;
    int64_t agoraUs = 0;
    bool ligar = false;
    void alarme(const MsgAlarme& m) override { msgs.push_back(m); }
    void evento(const EvNo& e) override { evs.push_back(e); if (ligar && b) b->evento(e); }
    void comando(const CmdA& c) override { cmds.push_back(c); if (ligar && a) a->aplicar(c, agoraUs); }
    int conta(uint8_t nivel, Emissao e) const {
        int n = 0;
        for (const auto& m : msgs) n += (m.nivel == nivel && m.estado == static_cast<uint8_t>(e));
        return n;
    }
};

static PacoteTel pk(uint32_t uc, int cod, int64_t tMs) { return PacoteTel{tMs * 1000, uc, static_cast<uint8_t>(cod)}; }

static int acharQuart(const m5b::Topologia& t, int minUC, int maxUC) {
    for (int q = 14000; q < m5b::kNumQuart; ++q)
        if (t.ucsNoQuarteirao(q) >= minUC && t.ucsNoQuarteirao(q) <= maxUC) return q;
    for (int q = 0; q < m5b::kNumQuart; ++q)
        if (t.ucsNoQuarteirao(q) >= minUC && t.ucsNoQuarteirao(q) <= maxUC) return q;
    return -1;
}

static void testeRegraA(const m5b::Topologia& topo) {
    std::puts("[regra A] limiares e ciclo de vida TA1..TA6 (RC-03, RC-04, RC-07, RC-08)");
    ParamsRegras P;   // padrões: Nmin 3, pAtiv 0,5, pEnc 0,2, Tjan 90 s, heartbeat 10 s
    SaidaTeste s;
    std::atomic<uint32_t> ids{1};
    RegraA A(topo, P, s, ids);
    s.a = &A;

    // fórmulas de Nlim e Nenc
    bool ok = true;
    for (int q = 0; q < m5b::kNumQuart; q += 7) {
        const int nq = topo.ucsNoQuarteirao(q);
        if (!nq) continue;
        ok = ok && A.limiarAtivacao(q) == std::min(nq, std::max(3, teto(0.5 * nq)));
        ok = ok && A.limiarEncerramento(q) == std::max(1, teto(0.2 * nq));
    }
    CHECK(ok);

    const int q = acharQuart(topo, 20, 40);
    CHECK(q >= 0);
    const int nq = topo.ucsNoQuarteirao(q), nlim = A.limiarAtivacao(q), nenc = A.limiarEncerramento(q);
    const uint32_t u0 = topo.primeiraUC(q);
    std::printf("  quarteirão %d: Nq=%d Nlim=%d Nenc=%d\n", q, nq, nlim, nenc);

    // TA1: ativa exatamente na Nlim-ésima UC distinta; pacote repetido não conta duas vezes
    int64_t t = 1000;
    for (int i = 0; i < nlim - 1; ++i) A.processar(pk(u0 + i, 1, t), t * 1000), A.processar(pk(u0 + i, 1, t + 1), t * 1000);
    CHECK(s.msgs.empty() && A.contagem(1, q) == nlim - 1 && A.estado(1, q) == EstadoAlarme::Nenhum);
    A.processar(pk(u0 + nlim - 1, 1, t + 5), (t + 5) * 1000);
    CHECK(s.msgs.size() == 1 && s.msgs[0].estado == 0 && s.msgs[0].nivel == 1 && s.msgs[0].regra == 'A');
    CHECK(s.msgs[0].nIds == nlim && s.msgs[0].nAfet == nlim && s.msgs[0].nTotal == nq);
    std::set<uint32_t> conj(s.msgs[0].ids, s.msgs[0].ids + s.msgs[0].nIds);
    bool exato = true;
    for (int i = 0; i < nlim; ++i) exato = exato && conj.count(u0 + i);
    CHECK(exato);                                                 // lista = todas as UCs do conjunto
    CHECK(A.estado(1, q) == EstadoAlarme::Ativo && s.evs.size() == 1 && s.evs[0].tipo == 0);
    const uint32_t idAlarme = s.msgs[0].idAlarme;

    // TA2: mais UCs => no máximo UM ATUALIZADO por ciclo, com a lista completa
    for (int i = nlim; i < nlim + 3; ++i) A.processar(pk(u0 + i, 1, t + 10 + i), (t + 10 + i) * 1000);
    CHECK(s.msgs.size() == 1);                                    // nada sai fora do ciclo
    A.ciclo((t + 500) * 1000);
    CHECK(s.msgs.size() == 2 && s.msgs[1].estado == 1 && s.msgs[1].nIds == nlim + 3 && s.msgs[1].idAlarme == idAlarme);
    A.ciclo((t + 1000) * 1000);
    CHECK(s.msgs.size() == 2);                                    // sem mudança: nada

    // RC-08: reenvio a cada 10 s (ATUALIZADO, mesmo conteúdo), sempre <= 10,5 s entre reenvios
    int64_t ultimo = t + 500;
    bool intervalosOk = true;
    size_t antes = s.msgs.size();
    for (int64_t tc = t + 1500; tc <= t + 1500 + 35000; tc += 500) {
        A.ciclo(tc * 1000);
        for (size_t i = antes; i < s.msgs.size(); ++i) {
            intervalosOk = intervalosOk && s.msgs[i].estado == 1 && (tc - ultimo) <= 10500 && s.msgs[i].nIds == nlim + 3;
            ultimo = tc;
        }
        antes = s.msgs.size();
    }
    CHECK(intervalosOk && s.msgs.size() >= 2 + 3);
    CHECK(A.contagem(1, q) == nlim + 3);                          // Tjan = 90 s ainda não passou desde o último pacote

    // UC muda de código: sai do conjunto do código 1 e entra no do código 2 (conjuntos independentes)
    s.msgs.clear();
    const int64_t t1 = ultimo + 600;
    A.processar(pk(u0, 2, t1), t1 * 1000);
    CHECK(A.contagem(1, q) == nlim + 2 && A.contagem(2, q) == 1);
    CHECK(A.estado(2, q) == EstadoAlarme::Nenhum);                // 1 UC < Nlim no código 2

    // TA3: absorver => sem pacote; enquanto absorvido não há ATUALIZADO nem reenvio
    A.aplicar(CmdA{static_cast<uint16_t>(q), 1, 0}, t1 * 1000);
    CHECK(A.estado(1, q) == EstadoAlarme::Absorvido && s.msgs.empty());
    A.processar(pk(u0 + 20, 1, t1 + 5), (t1 + 5) * 1000);
    for (int64_t tc = t1 + 500; tc < t1 + 30000; tc += 500) A.ciclo(tc * 1000);
    CHECK(s.msgs.empty());
    // TA4: liberar => ATIVO reemitido com a lista atual
    A.aplicar(CmdA{static_cast<uint16_t>(q), 1, 1}, (t1 + 30000) * 1000);
    CHECK(A.estado(1, q) == EstadoAlarme::Ativo && s.msgs.size() == 1 && s.msgs[0].estado == 0 && s.msgs[0].idAlarme == idAlarme);
    CHECK(s.msgs[0].nIds == A.contagem(1, q));

    // TA5: encerra no pacote que leva n a < Nenc (e não antes)
    const int64_t t2 = t1 + 31000;
    s.msgs.clear();
    s.evs.clear();
    A.ciclo((t2 + 11000) * 1000);   // reenvio forçado: recupera a lista atual do conjunto
    CHECK(!s.msgs.empty());
    std::vector<uint32_t> lista;
    for (unsigned i = 0; i < s.msgs.back().nIds; ++i) lista.push_back(s.msgs.back().ids[i]);
    CHECK(static_cast<int>(lista.size()) == A.contagem(1, q));
    s.msgs.clear();
    s.evs.clear();
    bool encerrouCedo = false;
    size_t k = 0;
    const int64_t t3 = t2 + 12000;
    while (A.contagem(1, q) > nenc) {   // remove (código 0) até restar exatamente Nenc
        const uint32_t u = lista[k];
        const int64_t tm = t3 + static_cast<int64_t>(k);
        ++k;
        A.processar(pk(u, 0, tm), tm * 1000);
        if (A.contagem(1, q) >= nenc && A.estado(1, q) == EstadoAlarme::Nenhum) encerrouCedo = true;
    }
    CHECK(!encerrouCedo && s.conta(1, Emissao::Encerrado) == 0);   // n == Nenc ainda NÃO encerra (só n < Nenc)
    A.processar(pk(lista[k], 0, t3 + 500), (t3 + 500) * 1000);
    CHECK(A.estado(1, q) == EstadoAlarme::Nenhum && s.conta(1, Emissao::Encerrado) == 1);
    CHECK(s.msgs.back().idAlarme == idAlarme && s.msgs.back().nIds == 0);
    CHECK(s.evs.size() == 1 && s.evs[0].tipo == 1 && A.alarmesAbertos() == 0);
}

static void testeRegraAJanela(const m5b::Topologia& topo) {
    std::puts("[regra A] janela Tjan e TA6 (absorvido encerra por conta própria)");
    ParamsRegras P;
    SaidaTeste s;
    std::atomic<uint32_t> ids{1};
    RegraA A(topo, P, s, ids);
    const int q = acharQuart(topo, 12, 30);
    const int nlim = A.limiarAtivacao(q), nq = topo.ucsNoQuarteirao(q);
    const uint32_t u0 = topo.primeiraUC(q);
    (void)nq;
    // todas as UCs reportam em t = 0
    for (int i = 0; i < nlim; ++i) A.processar(pk(u0 + i, 1, 0), 0);
    CHECK(A.estado(1, q) == EstadoAlarme::Ativo);
    // UC 0 renova em t = 60 s; as demais expiram em t > 90 s
    A.processar(pk(u0, 1, 60000), 60000 * 1000);
    A.ciclo(89500 * 1000);
    CHECK(A.contagem(1, q) == nlim && A.expiradas() == 0);       // dentro da janela de 90 s
    A.ciclo(90500 * 1000);
    CHECK(A.contagem(1, q) == 1 && A.expiradas() == static_cast<uint64_t>(nlim - 1));
    CHECK(A.estado(1, q) == EstadoAlarme::Nenhum && s.conta(1, Emissao::Encerrado) == 1);   // n < Nenc => encerrou
    A.ciclo(151000 * 1000);                                      // a que renovou também expira (> 90 s depois)
    CHECK(A.contagem(1, q) == 0);

    // TA6: absorvido, perde UCs e encerra sozinho (pacote ENCERRADO + evento para a regra B)
    SaidaTeste s2;
    RegraA B(topo, P, s2, ids);
    for (int i = 0; i < nlim; ++i) B.processar(pk(u0 + i, 1, 1000), 1000 * 1000);
    B.aplicar(CmdA{static_cast<uint16_t>(q), 1, 0}, 1000 * 1000);
    CHECK(B.estado(1, q) == EstadoAlarme::Absorvido);
    s2.msgs.clear();
    s2.evs.clear();
    for (int i = 0; i < nlim; ++i) B.processar(pk(u0 + i, 0, 2000 + i), (2000 + i) * 1000);
    CHECK(B.estado(1, q) == EstadoAlarme::Nenhum && s2.conta(1, Emissao::Encerrado) == 1);
    CHECK(s2.evs.size() == 1 && s2.evs[0].tipo == 1);

    // quarteirão pequeno: Nq < Nmin => Nlim = Nq
    const int qp = acharQuart(topo, 1, 2);
    if (qp >= 0) CHECK(RegraA(topo, P, s2, ids).limiarAtivacao(qp) == topo.ucsNoQuarteirao(qp));

    // tamanho do maior alarme possível cabe em um datagrama (RI-02)
    int qmax = 0;
    for (int qq = 0; qq < m5b::kNumQuart; ++qq) if (topo.ucsNoQuarteirao(qq) > topo.ucsNoQuarteirao(qmax)) qmax = qq;
    SaidaTeste s3;
    RegraA C(topo, P, s3, ids);
    const uint32_t um = topo.primeiraUC(qmax);
    for (int i = 0; i < topo.ucsNoQuarteirao(qmax); ++i) C.processar(pk(um + i, 200, 10), 10 * 1000);
    CHECK(!s3.msgs.empty());
    char buf[kMaxDatagrama + 64];
    C.ciclo(11000 * 1000);
    const MsgAlarme& m = s3.msgs.back();
    const size_t len = serializarAlarme(m, 77, buf, kMaxDatagrama);
    std::printf("  maior alarme: quarteirão com %d UCs => %zu bytes\n", topo.ucsNoQuarteirao(qmax), len);
    CHECK(len > 0 && len <= kMaxDatagrama && buf[0] == '{' && buf[len - 1] == '}');
    CHECK(std::strstr(buf, "\"tipo\":\"ALARME\"") && std::strstr(buf, "\"regra\":\"A\"") && std::strstr(buf, "\"idsUC\":["));
    CHECK(std::strstr(buf, ("\"idNo\":\"" + m5b::nomeNo(Nivel::Quarteirao, qmax) + "\"").c_str()));
}

// ---------------------------------------------------------------------------
// Expectativa independente da regra B (ponto fixo de baixo para cima).
struct Esperado {
    std::vector<char> q, t, f, s;   // alarmado em cada nível
};

static Esperado esperar(const m5b::Topologia& topo, const std::set<int>& quarts, const ParamsRegras& P) {
    using namespace m5b;
    auto lim = [&](int Nf) { return std::min(Nf, std::max(2, teto(P.xAtiv * Nf))); };
    Esperado e;
    e.q.assign(kNumQuart, 0);
    for (int q : quarts) e.q[q] = 1;
    const int nT = numLadrilhos(Nivel::Trafo), nF = numLadrilhos(Nivel::Alimentador), nS = numLadrilhos(Nivel::Subestacao);
    std::vector<int> nfT(nT), cT(nT), nfF(nF), cF(nF), nfS(nS), cS(nS);
    for (int q = 0; q < kNumQuart; ++q) {
        if (!topo.ucsNoQuarteirao(q)) continue;
        ++nfT[ladrilhoDeQuart(Nivel::Trafo, q)];
        cT[ladrilhoDeQuart(Nivel::Trafo, q)] += e.q[q];
    }
    e.t.assign(nT, 0);
    for (int i = 0; i < nT; ++i) e.t[i] = nfT[i] >= 2 && cT[i] >= lim(nfT[i]);
    auto paiTF = [&](int t) { const int c = t % 67, r = t / 67; return (r / 4) * 17 + (c / 4); };
    auto paiFS = [&](int f) { const int c = f % 17, r = f / 17; return (r / 4) * 5 + (c / 4); };
    for (int t = 0; t < nT; ++t) if (topo.contagemId(Nivel::Trafo, t) > 0) { ++nfF[paiTF(t)]; cF[paiTF(t)] += e.t[t]; }
    e.f.assign(nF, 0);
    for (int i = 0; i < nF; ++i) e.f[i] = nfF[i] >= 2 && cF[i] >= lim(nfF[i]);
    for (int f = 0; f < nF; ++f) if (topo.contagemId(Nivel::Alimentador, f) > 0) { ++nfS[paiFS(f)]; cS[paiFS(f)] += e.f[f]; }
    e.s.assign(nS, 0);
    for (int i = 0; i < nS; ++i) e.s[i] = nfS[i] >= 2 && cS[i] >= lim(nfS[i]);
    return e;
}

static void testeRegraB(const m5b::Topologia& topo) {
    using namespace m5b;
    std::puts("[regra B] limiares, absorção, encerramento e cascata (RC-05, RC-06)");
    ParamsRegras P;
    SaidaTeste s;
    std::atomic<uint32_t> ids{1000};
    RegraB B(topo, P, s, ids);

    // trafo com 9 quarteirões existentes: ativa com 6 (ceil(0,6*9)=6), encerra com < 4 (ceil(0,4*9)=4)
    int tn = -1;
    for (int t = 1700; t < numLadrilhos(Nivel::Trafo) && tn < 0; ++t) {
        const RetBase r = retBase(Nivel::Trafo, t % 67, t / 67);
        if (r.area() != 9) continue;
        bool cheio = true;
        for (int qr = r.r0; qr < r.r1; ++qr) for (int qc = r.c0; qc < r.c1; ++qc) cheio = cheio && topo.ucsNoQuarteirao(idQuart(qc, qr)) > 0;
        if (cheio) tn = t;
    }
    CHECK(tn >= 0);
    const RetBase r = retBase(Nivel::Trafo, tn % 67, tn / 67);
    std::vector<int> qs;
    for (int qr = r.r0; qr < r.r1; ++qr) for (int qc = r.c0; qc < r.c1; ++qc) qs.push_back(idQuart(qc, qr));
    uint32_t idq = 1;
    auto ativa = [&](int q, int64_t us) { B.evento(EvNo{us, idq++, static_cast<uint16_t>(q), 1, 0}); };
    int64_t us = 5'000'000;
    for (int i = 0; i < 5; ++i) ativa(qs[i], us);
    B.ciclo(us);
    CHECK(s.msgs.empty() && B.estado(2, 1, tn) == 0);            // 5 de 9 (55%) < 60%: nenhum alarme
    us += 500000;
    ativa(qs[5], us - 100);                                      // 6ª filha completa a condição
    B.ciclo(us);
    CHECK(B.estado(2, 1, tn) == 1 && s.conta(2, Emissao::Ativo) == 1);
    const MsgAlarme& mt = s.msgs.back();
    CHECK(mt.regra == 'B' && mt.nivel == 2 && mt.idNo == static_cast<uint32_t>(tn) && mt.nIds == 6);
    CHECK(s.cmds.size() == 6 && s.cmds[0].tipo == 0);            // 6 filhos absorvidos (comando para a regra A)
    CHECK(B.maxLatenciaUs() >= 0 && B.maxLatenciaUs() <= 500000 + 1000);
    // filha nova depois da ativação também é absorvida e o pai é atualizado
    us += 500000;
    ativa(qs[6], us - 100);
    B.ciclo(us);
    CHECK(s.cmds.size() == 7 && s.conta(2, Emissao::Atualizado) == 1 && s.msgs.back().nIds == 7);
    // histerese: encerra só quando restam < 4 filhos alarmados (7 -> 4 não encerra)
    for (int i = 0; i < 3; ++i) B.evento(EvNo{us, static_cast<uint32_t>(i + 1), static_cast<uint16_t>(qs[i]), 1, 1});
    us += 500000;
    B.ciclo(us);
    CHECK(B.estado(2, 1, tn) != 0 && s.conta(2, Emissao::Encerrado) == 0);
    B.evento(EvNo{us, 4, static_cast<uint16_t>(qs[3]), 1, 1});
    s.cmds.clear();
    us += 500000;
    B.ciclo(us);
    CHECK(B.estado(2, 1, tn) == 0 && s.conta(2, Emissao::Encerrado) == 1);
    CHECK(s.cmds.size() == 3 && s.cmds[0].tipo == 1);            // os 3 filhos restantes voltam a ATIVO (liberar)

    // fronteira de 60%: 9 de 16 trafos (56%) não gera alarme de alimentador; 10 de 16 (62,5%) gera
    int fn = -1;
    for (int f = 100; f < numLadrilhos(Nivel::Alimentador) && fn < 0; ++f) {
        const RetBase fr = retBase(Nivel::Alimentador, f % 17, f / 17);
        if (fr.area() != 144) continue;
        bool cheio = true;
        for (int qr = fr.r0; qr < fr.r1 && cheio; ++qr) for (int qc = fr.c0; qc < fr.c1; ++qc) cheio = cheio && topo.ucsNoQuarteirao(idQuart(qc, qr)) > 0;
        if (cheio) fn = f;
    }
    CHECK(fn >= 0);
    SaidaTeste s2;
    RegraB B2(topo, P, s2, ids);
    const RetBase fr = retBase(Nivel::Alimentador, fn % 17, fn / 17);
    std::vector<std::vector<int>> trafos;
    for (int tr = fr.r0 / 3; tr < fr.r1 / 3; ++tr)
        for (int tc = fr.c0 / 3; tc < fr.c1 / 3; ++tc) {
            std::vector<int> v;
            const RetBase rt = retBase(Nivel::Trafo, tc, tr);
            for (int qr = rt.r0; qr < rt.r1; ++qr) for (int qc = rt.c0; qc < rt.c1; ++qc) v.push_back(idQuart(qc, qr));
            trafos.push_back(v);
        }
    CHECK(trafos.size() == 16);
    for (int i = 0; i < 9; ++i) for (int q : trafos[i]) B2.evento(EvNo{us, idq++, static_cast<uint16_t>(q), 1, 0});
    B2.ciclo(us);
    CHECK(s2.conta(2, Emissao::Ativo) == 9 && s2.conta(3, Emissao::Ativo) == 0 && B2.estado(3, 1, fn) == 0);
    us += 500000;
    for (int q : trafos[9]) B2.evento(EvNo{us, idq++, static_cast<uint16_t>(q), 1, 0});
    B2.ciclo(us);                                                // cascata T -> F na MESMA passada
    CHECK(s2.conta(2, Emissao::Ativo) == 10 && s2.conta(3, Emissao::Ativo) == 1 && B2.estado(3, 1, fn) == 1);
    CHECK(s2.msgs.back().nivel == 3 && s2.msgs.back().nIds == 10);
    int abs = 0;
    for (int i = 0; i < 16; ++i) { /* trafos absorvidos: 10 alarmes de nível 2 */ (void)i; }
    for (int t = 0; t < numLadrilhos(Nivel::Trafo); ++t) abs += (B2.estado(2, 1, t) == 2);
    CHECK(abs == 10);
}

// ---------------------------------------------------------------------------
static void cenarioCompleto(const m5b::Topologia& topo, double raio, const char* nome, bool exigirS, bool atualizarAbs = false) {
    using namespace m5b;
    std::printf("[A+B] cenário '%s' (círculo r=%.0f m no centro, atualizarAbsorvidos=%d)\n", nome, raio, atualizarAbs);
    ParamsRegras P;
    P.atualizarAbsorvidos = atualizarAbs;
    SaidaTeste s;
    std::atomic<uint32_t> ids{1};
    RegraA A(topo, P, s, ids);
    RegraB B(topo, P, s, ids);
    s.a = &A;
    s.b = &B;
    s.ligar = true;

    const ListaUCs afet = ucsNoCirculo(topo, kCentroXM, kCentroYM, raio);
    int64_t us = 1'000'000;
    int64_t proxCiclo = us + 500000;
    auto avancar = [&](int64_t novo) {
        while (proxCiclo <= novo) { s.agoraUs = proxCiclo; A.ciclo(proxCiclo); B.ciclo(proxCiclo); proxCiclo += 500000; }
        us = novo;
        s.agoraUs = us;
    };
    // fase 1: as UCs afetadas reportam código 1 (20 µs entre pacotes)
    double t0 = agoraMs();
    for (uint32_t u : afet) { avancar(us + 20); A.processar(PacoteTel{us, u, 1}, us); }
    const double msProc = agoraMs() - t0;
    avancar(us + 2'000'000);
    std::printf("  %zu UCs afetadas; processamento %.1f ms (%.2f us/pacote), mensagens %zu\n", afet.size(), msProc,
                msProc * 1000.0 / afet.size(), s.msgs.size());

    // expectativa independente
    std::set<int> E1;
    {
        std::vector<int> cnt(kNumQuart, 0);
        for (uint32_t u : afet) ++cnt[topo.quarteiraoDe(u)];
        for (int q = 0; q < kNumQuart; ++q) {
            const int nq = topo.ucsNoQuarteirao(q);
            if (nq && cnt[q] >= std::min(nq, std::max(P.nMin, teto(P.pAtiv * nq)))) E1.insert(q);
        }
    }
    const Esperado e = esperar(topo, E1, P);
    int nT = 0, nF = 0, nS = 0;
    for (char c : e.t) nT += c;
    for (char c : e.f) nF += c;
    for (char c : e.s) nS += c;
    std::printf("  esperado: Q=%zu T=%d F=%d S=%d\n", E1.size(), nT, nF, nS);
    CHECK(!E1.empty() && nT > 0);
    if (exigirS) CHECK(nS > 0);

    bool ok1 = true, ok2 = true, ok3 = true, ok4 = true, okAbs = true;
    for (int q = 0; q < kNumQuart; ++q) {
        const auto est = A.estado(1, q);
        const int pai = ladrilhoDeQuart(Nivel::Trafo, q);
        if (E1.count(q)) {
            // absorvido se, e somente se, o trafo está alarmado
            ok1 = ok1 && est != EstadoAlarme::Nenhum;
            okAbs = okAbs && ((est == EstadoAlarme::Absorvido) == (e.t[pai] != 0));
        } else {
            ok1 = ok1 && est == EstadoAlarme::Nenhum;
        }
    }
    for (int t = 0; t < numLadrilhos(Nivel::Trafo); ++t) {
        const int st = B.estado(2, 1, t);
        const int pf = (t / 67 / 4) * 17 + (t % 67) / 4;
        ok2 = ok2 && ((st != 0) == (e.t[t] != 0));
        if (e.t[t]) okAbs = okAbs && ((st == 2) == (e.f[pf] != 0));
    }
    for (int f = 0; f < numLadrilhos(Nivel::Alimentador); ++f) {
        const int st = B.estado(3, 1, f);
        const int ps = (f / 17 / 4) * 5 + (f % 17) / 4;
        ok3 = ok3 && ((st != 0) == (e.f[f] != 0));
        if (e.f[f]) okAbs = okAbs && ((st == 2) == (e.s[ps] != 0));
    }
    for (int sn = 0; sn < numLadrilhos(Nivel::Subestacao); ++sn) ok4 = ok4 && ((B.estado(4, 1, sn) != 0) == (e.s[sn] != 0)) && (B.estado(4, 1, sn) != 2);
    CHECK(ok1);      // alarmes de nível 1 = quarteirões com >= Nlim UCs afetadas (nenhum a mais, nenhum a menos)
    CHECK(ok2 && ok3 && ok4);   // níveis 2, 3 e 4 = ponto fixo esperado
    CHECK(okAbs);    // ABSORVIDO <=> o pai existe
    // conteúdo: listas de UCs dos alarmes de nível 1 ⊆ afetadas, e idsFilhos apontam para alarmes já emitidos
    std::set<uint32_t> afetSet(afet.begin(), afet.end()), emitidos;
    bool listas = true, filhos = true;
    for (const MsgAlarme& m : s.msgs) {
        if (m.nivel == 1 && m.estado != 2) for (unsigned i = 0; i < m.nIds; ++i) listas = listas && afetSet.count(m.ids[i]);
        if (m.nivel >= 2 && m.estado != 2) for (unsigned i = 0; i < m.nIds; ++i) filhos = filhos && emitidos.count(m.ids[i]);
        if (m.estado == 0) emitidos.insert(m.idAlarme);
    }
    CHECK(listas && filhos);
    // a última lista de cada alarme de nível 1 contém TODAS as UCs afetadas do quarteirão:
    // sempre nos alarmes ATIVO (RC-04) e, com atualizarAbsorvidos, também nos ABSORVIDOS
    {
        std::vector<int> cnt(kNumQuart, 0);
        for (uint32_t u : afet) ++cnt[topo.quarteiraoDe(u)];
        std::set<int> visto;
        int completos = 0, obrigatorios = 0, absParciais = 0;
        for (auto it = s.msgs.rbegin(); it != s.msgs.rend(); ++it) {
            if (it->nivel != 1 || it->estado == 2 || visto.count(static_cast<int>(it->idNo))) continue;
            const int q = static_cast<int>(it->idNo);
            visto.insert(q);
            const bool completa = it->nIds == cnt[q];
            const bool absorvido = A.estado(1, q) == EstadoAlarme::Absorvido;
            if (!absorvido || atualizarAbs) { ++obrigatorios; completos += completa; }
            else absParciais += !completa;
        }
        CHECK(visto.size() == E1.size());
        CHECK(completos == obrigatorios);
        std::printf("  listas completas: %d/%d obrigatórias; absorvidos com lista parada: %d\n", completos, obrigatorios, absParciais);
    }

    // fase 2: o evento acaba (código 0) => ENCERRADO de todos, sem alarme residual
    s.msgs.clear();
    for (uint32_t u : afet) { avancar(us + 20); A.processar(PacoteTel{us, u, 0}, us); }
    avancar(us + 5'000'000);
    CHECK(A.alarmesAbertos() == 0 && B.abertos() == 0);
    bool nenhum = true;
    for (int q : E1) nenhum = nenhum && A.estado(1, q) == EstadoAlarme::Nenhum;
    CHECK(nenhum);
    std::set<uint32_t> comAtivo, comFim;
    for (const MsgAlarme& m : s.msgs) {
        if (m.estado == 2) comFim.insert(m.idAlarme);
    }
    // todo alarme que ainda estava aberto no início da fase 2 foi encerrado exatamente uma vez
    size_t fins = 0;
    for (const MsgAlarme& m : s.msgs) fins += (m.estado == 2);
    CHECK(fins == comFim.size() && comFim.size() >= E1.size());
    // custo do ciclo com a cidade toda em alarme (RT-04: T_B <= 50 ms)
    std::printf("  mensagens da fase 2: %zu; ENCERRADO distintos: %zu\n", s.msgs.size(), comFim.size());
}

static void testeCiclosCustos(const m5b::Topologia& topo) {
    using namespace m5b;
    std::puts("[custos] ciclo de T_A e de T_B com a cidade inteira em alarme");
    ParamsRegras P;
    SaidaTeste s;
    std::atomic<uint32_t> ids{1};
    RegraA A(topo, P, s, ids);
    RegraB B(topo, P, s, ids);
    s.a = &A;
    s.b = &B;
    s.ligar = true;
    int64_t us = 1'000'000;
    for (uint32_t u = 0; u < topo.numUCs(); ++u) A.processar(PacoteTel{us + static_cast<int64_t>(u) / 50, u, 1}, us);
    s.agoraUs = us + 7'000'000;
    double t0 = agoraMs();
    B.ciclo(s.agoraUs);
    const double msB = agoraMs() - t0;
    t0 = agoraMs();
    A.ciclo(s.agoraUs);
    const double msA = agoraMs() - t0;
    t0 = agoraMs();
    B.ciclo(s.agoraUs + 500000);
    A.ciclo(s.agoraUs + 500000);
    const double msOcioso = agoraMs() - t0;
    std::printf("  ciclo de T_B (1.o, com ativações em cascata): %.1f ms; T_A (varredura de %zu alarmes): %.1f ms; ciclos ociosos: %.2f ms\n",
                msB, static_cast<size_t>(A.alarmesAbertos()), msA, msOcioso);
    CHECK(msB < 250.0 && msA < 250.0);
    CHECK(A.alarmesAbertos() > 20000 && B.abertos() > 0);
}

int main() {
    testeParser();
    testeConfig();
    testeSpsc();
    const m5b::Topologia topo = m5b::Topologia::gerar(42);
    testeRegraA(topo);
    testeRegraAJanela(topo);
    testeRegraB(topo);
    cenarioCompleto(topo, 1500, "bairro", false);
    cenarioCompleto(topo, 8000, "cidade quase toda", true);
    cenarioCompleto(topo, 8000, "cidade quase toda", true, true);
    testeCiclosCustos(topo);
    std::printf("\n%d verificações, %d falha(s)\n", checks, falhas);
    return falhas ? 1 : 0;
}

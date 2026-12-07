// Testes unitários do núcleo do 5b (sem Qt, sem rede).  Saída 0 = tudo passou.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>

#include "eventos.hpp"
#include "niveis.hpp"
#include "selecao.hpp"
#include "topologia.hpp"

using namespace m5b;

static int falhas = 0, checks = 0;
#define CHECK(c)                                                                  \
    do {                                                                          \
        ++checks;                                                                 \
        if (!(c)) { ++falhas; std::printf("  FALHOU %s:%d: %s\n", __FILE__, __LINE__, #c); } \
    } while (0)

static double agoraMs() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

static void testeNiveis() {
    std::puts("[niveis] dimensões e geometria dos ladrilhos");
    CHECK(numLadrilhos(Nivel::Quarteirao) == 30000);
    CHECK(numLadrilhos(Nivel::Trafo) == 3350);
    CHECK(numLadrilhos(Nivel::Alimentador) == 221);
    CHECK(numLadrilhos(Nivel::Subestacao) == 20);
    // ladrilhos de borda são parciais
    RetBase r = retBase(Nivel::Trafo, 66, 49);
    CHECK(r.c0 == 198 && r.c1 == 200 && r.r0 == 147 && r.r1 == 150 && r.area() == 6);
    r = retBase(Nivel::Subestacao, 4, 3);
    CHECK(r.c0 == 192 && r.c1 == 200 && r.r0 == 144 && r.r1 == 150 && r.area() == 48);
    CHECK(nomeNo(Nivel::Quarteirao, 4512) == "Q-004512");
    CHECK(nomeNo(Nivel::Alimentador, 17) == "F-017");
    // cada quarteirão pertence ao ladrilho que o contém e a hierarquia é aninhada
    bool ok = true;
    for (int q = 0; q < kNumQuart && ok; ++q) {
        const int qc = q % kQCols, qr = q / kQCols;
        for (int n = 0; n < kNumNiveis; ++n) {
            const Nivel nv = static_cast<Nivel>(n);
            const int id = ladrilhoDeQuart(nv, q), e = especNivel(nv).cols;
            const RetBase b = retBase(nv, id % e, id / e);
            ok = ok && qc >= b.c0 && qc < b.c1 && qr >= b.r0 && qr < b.r1;
        }
        const int t = ladrilhoDeQuart(Nivel::Trafo, q), f = ladrilhoDeQuart(Nivel::Alimentador, q);
        const int tc = t % 67, tr = t / 67;
        ok = ok && f == (tr / 4) * 17 + (tc / 4);
        const int fc = f % 17, fr = f / 17;
        ok = ok && ladrilhoDeQuart(Nivel::Subestacao, q) == (fr / 4) * 5 + (fc / 4);
    }
    CHECK(ok);
}

static void testeSelecao() {
    std::puts("[selecao] seleção na grade base, estados parcial/total, mistura de níveis");
    Selecao s;
    s.definirLadrilho(Nivel::Trafo, 10, 10, true);
    CHECK(s.numQuarteiroes() == 9);
    CHECK(s.estado(Nivel::Trafo, 10, 10) == EstadoLadrilho::Total);
    CHECK(s.estado(Nivel::Trafo, 11, 10) == EstadoLadrilho::Vazio);
    CHECK(s.estado(Nivel::Alimentador, 2, 2) == EstadoLadrilho::Parcial);   // trafo (10,10) está no alim. (2,2)
    CHECK(s.estado(Nivel::Quarteirao, 30, 30) == EstadoLadrilho::Total);
    CHECK(s.estado(Nivel::Quarteirao, 29, 30) == EstadoLadrilho::Vazio);
    // completar o alimentador (2,2) inteiro = 12x12 = 144 quarteirões
    s.definirLadrilho(Nivel::Alimentador, 2, 2, true);
    CHECK(s.numQuarteiroes() == 144);
    CHECK(s.estado(Nivel::Alimentador, 2, 2) == EstadoLadrilho::Total);
    CHECK(s.estado(Nivel::Trafo, 8, 8) == EstadoLadrilho::Total);   // todos os 16 trafos
    // remover um trafo por dentro deixa o alimentador parcial
    s.definirLadrilho(Nivel::Trafo, 9, 9, false);
    CHECK(s.numQuarteiroes() == 135);
    CHECK(s.estado(Nivel::Alimentador, 2, 2) == EstadoLadrilho::Parcial);
    // ladrilho de borda: subestação (4,3) cobre apenas 8x6 = 48 quarteirões
    s.limpar();
    s.definirLadrilho(Nivel::Subestacao, 4, 3, true);
    CHECK(s.numQuarteiroes() == 48);
    CHECK(s.estado(Nivel::Subestacao, 4, 3) == EstadoLadrilho::Total);
    // arrastar um retângulo de ladrilhos (qualquer ordem de cantos)
    s.limpar();
    s.definirRetLadrilhos(Nivel::Trafo, 5, 4, 3, 2, true);   // 3x3 trafos = 81 quarteirões
    CHECK(s.numQuarteiroes() == 81);
    s.definirRetLadrilhos(Nivel::Trafo, -5, -5, 1000, 1000, true);   // limitado à cidade
    CHECK(s.numQuarteiroes() == kNumQuart);
    auto lst = s.quarteiroes();
    CHECK(static_cast<int>(lst.size()) == kNumQuart && lst.front() == 0 && lst.back() == kNumQuart - 1);
    s.limpar();
    CHECK(s.numQuarteiroes() == 0);
    // círculo: ~ pi r^2 / (100 m)^2 quarteirões
    s.definirCirculo(10000, 7500, 1000, true);
    CHECK(std::abs(s.numQuarteiroes() - 314) < 15);
}

static void testeTopologia() {
    std::puts("[topologia] geração, calibração, hash, CSV");
    const double t0 = agoraMs();
    const Topologia a = Topologia::gerar(42);
    std::printf("  geração: %.0f ms, lambda central calibrado = %.2f\n", agoraMs() - t0, a.lambdaCentral());
    CHECK(a.numUCs() == 300000);
    int maxq = 0;
    long soma = 0;
    for (int q = 0; q < kNumQuart; ++q) { maxq = std::max(maxq, a.ucsNoQuarteirao(q)); soma += a.ucsNoQuarteirao(q); }
    CHECK(maxq <= kMaxUCPorQuart);
    CHECK(soma == 300000);
    for (int n = 0; n < kNumNiveis; ++n) {
        const Nivel nv = static_cast<Nivel>(n);
        long s = 0;
        for (int id = 0; id < numLadrilhos(nv); ++id) s += a.contagemId(nv, id);
        CHECK(s == 300000);
    }
    std::printf("  nós não vazios: Q=%d T=%d F=%d S=%d\n", a.nosNaoVazios(Nivel::Quarteirao),
                a.nosNaoVazios(Nivel::Trafo), a.nosNaoVazios(Nivel::Alimentador), a.nosNaoVazios(Nivel::Subestacao));
    CHECK(a.nosNaoVazios(Nivel::Trafo) > 3300 && a.nosNaoVazios(Nivel::Alimentador) == 221 &&
          a.nosNaoVazios(Nivel::Subestacao) == 20);
    // determinismo
    const Topologia b = Topologia::gerar(42), c = Topologia::gerar(43);
    CHECK(a.hash() == b.hash());
    CHECK(a.hash() != c.hash());
    // RG-01: densidade (centro d<=2 km) >= 5x (periferia d>=10 km)
    double sc = 0, sp = 0; long nc = 0, np = 0;
    for (int q = 0; q < kNumQuart; ++q) {
        const double dx = (q % kQCols + 0.5) * kQuartM - kCentroXM, dy = (q / kQCols + 0.5) * kQuartM - kCentroYM;
        const double d = std::sqrt(dx * dx + dy * dy);
        if (d <= 2000) { sc += a.ucsNoQuarteirao(q); ++nc; }
        if (d >= 10000) { sp += a.ucsNoQuarteirao(q); ++np; }
    }
    std::printf("  UCs/quarteirão: centro %.1f, periferia %.1f (razão %.1f)\n", sc / nc, sp / np, (sc / nc) / (sp / np));
    CHECK((sc / nc) >= 5.0 * (sp / np));
    // posição de cada UC dentro do seu quarteirão
    bool ok = true;
    for (uint32_t u = 0; u < a.numUCs() && ok; u += 7) {
        const int q = a.quarteiraoDe(u);
        ok = a.x(u) >= (q % kQCols) * 100.0 && a.x(u) < (q % kQCols + 1) * 100.0 &&
             a.y(u) >= (q / kQCols) * 100.0 && a.y(u) < (q / kQCols + 1) * 100.0;
    }
    CHECK(ok);
    // CSV ida e volta
    std::string erro;
    CHECK(a.salvarCSV("/tmp/m5b_cad.csv", erro));
    Topologia l;
    CHECK(Topologia::carregarCSV("/tmp/m5b_cad.csv", l, erro));
    CHECK(l.hash() == a.hash() && l.numUCs() == a.numUCs());
    // cadastro corrompido deve ser rejeitado
    FILE* f = std::fopen("/tmp/m5b_ruim.csv", "w");
    std::fputs("idUC,x,y,quarteirao,trafo,alimentador,subestacao\n0,5.0,5.0,0,0,0,0\n2,5.0,5.0,0,0,0,0\n", f);
    std::fclose(f);
    Topologia r;
    CHECK(!Topologia::carregarCSV("/tmp/m5b_ruim.csv", r, erro));
    f = std::fopen("/tmp/m5b_ruim2.csv", "w");
    std::fputs("idUC,x,y,quarteirao,trafo,alimentador,subestacao\n0,5.0,5.0,0,1,0,0\n", f);   // trafo errado
    std::fclose(f);
    CHECK(!Topologia::carregarCSV("/tmp/m5b_ruim2.csv", r, erro));
}

static void testeEventos() {
    std::puts("[eventos] áreas, sobreposição, dispersão, roda periódica");
    const Topologia t = Topologia::gerar(7);
    // círculo exato = força bruta (RG-03), incluindo bordas da cidade
    const double casos[][3] = {{10000, 7500, 300}, {100, 100, 800}, {19950, 14950, 1200}, {5003.3, 9999.9, 50}};
    for (const auto& c : casos) {
        ListaUCs bruta;
        for (uint32_t u = 0; u < t.numUCs(); ++u) {
            const double dx = t.x(u) - c[0], dy = t.y(u) - c[1];
            if (dx * dx + dy * dy <= c[2] * c[2]) bruta.push_back(u);
        }
        CHECK(ucsNoCirculo(t, c[0], c[1], c[2]) == bruta);
    }
    // quarteirões
    std::vector<uint16_t> qs = {0, 5, 199, 15000};
    ListaUCs lq = ucsNosQuarteiroes(t, qs);
    size_t esperado = 0;
    for (uint16_t q : qs) esperado += t.ucsNoQuarteirao(q);
    CHECK(lq.size() == esperado);
    // probabilidade de afetação
    std::mt19937 rng(1);
    ListaUCs todas = ucsNoCirculo(t, 10000, 7500, 3000);
    ListaUCs am = amostrarUCs(todas, 0.3, rng);
    const double n = todas.size(), sd = std::sqrt(n * 0.3 * 0.7);
    CHECK(std::abs(am.size() - 0.3 * n) < 4 * sd);
    CHECK(amostrarUCs(todas, 1.0, rng).size() == todas.size());
    CHECK(amostrarUCs(todas, 0.0, rng).empty());
    CHECK(std::is_sorted(am.begin(), am.end()));

    // sobreposição: A(cód 1) em círculo grande, B(cód 2) em círculo menor dentro/sobre A
    const uint32_t N = t.numUCs();
    EstadoEventos st(N);
    ListaUCs A = ucsNoCirculo(t, 10000, 7500, 2000), B = ucsNoCirculo(t, 10500, 7500, 1000);
    st.aplicar(montarEvento(1, 1, 0, "A", A, N));
    st.aplicar(montarEvento(2, 2, 0, "B", B, N));
    bool ok = true;
    for (uint32_t u : A) {
        const bool emB = std::binary_search(B.begin(), B.end(), u);
        ok = ok && st.codigo(u) == (emB ? 2 : 1);
    }
    CHECK(ok);
    CHECK(st.remover(2));   // UCs de B voltam ao evento mais recente que as cobre (A) ou 0
    ok = true;
    for (uint32_t u : B) ok = ok && st.codigo(u) == (std::binary_search(A.begin(), A.end(), u) ? 1 : 0);
    CHECK(ok);
    CHECK(st.remover(1));
    ok = true;
    for (uint32_t u : A) ok = ok && st.codigo(u) == 0;
    CHECK(ok && st.numEventos() == 0 && !st.remover(99));
    // três eventos encadeados: apagar o do meio não altera quem manda
    ListaUCs C = ucsNoCirculo(t, 10000, 7500, 1500);
    st.aplicar(montarEvento(10, 1, 0, "", A, N));
    st.aplicar(montarEvento(11, 2, 0, "", C, N));
    st.aplicar(montarEvento(12, 3, 0, "", B, N));
    st.remover(11);
    ok = true;
    for (uint32_t u : B) ok = ok && st.codigo(u) == 3;
    for (uint32_t u : C) if (!std::binary_search(B.begin(), B.end(), u)) ok = ok && st.codigo(u) == 1;
    CHECK(ok);

    // dispersão: cada UC exatamente uma vez, atrasos em [0, D], distribuição ~uniforme
    const int D = 10000;
    JobImediato j = montarJobImediato(A, D, 5);
    CHECK(j.ucs.size() == A.size() && j.desl.size() == static_cast<size_t>(D + 2));
    CHECK(j.desl.front() == 0 && j.desl.back() == A.size());
    ListaUCs ord = j.ucs;
    std::sort(ord.begin(), ord.end());
    CHECK(ord == A);
    size_t primeiraMetade = j.desl[D / 2 + 1];
    CHECK(std::abs(double(primeiraMetade) / A.size() - 0.5) < 0.02);
    CHECK(montarJobImediato(A, 0, 1).desl.size() == 2);   // dispersão zero: tudo no bucket 0

    // roda periódica: cada UC uma vez, no slot da sua fase
    RodaPeriodica roda(N, 60000, 3);
    std::vector<char> visto(N, 0);
    ok = true;
    size_t total = 0;
    for (int s = 0; s < 60000; ++s)
        for (const uint32_t* p = roda.inicio(s); p != roda.fim(s); ++p) {
            ok = ok && !visto[*p] && roda.fase(*p) == s;
            visto[*p] = 1;
            ++total;
        }
    CHECK(ok && total == N);

    // custos do caminho de criação de um evento "cidade toda" (RG-03: <= 100 ms)
    double t0 = agoraMs();
    ListaUCs todos = ucsNoCirculo(t, 10000, 7500, 20000);
    const double msArea = agoraMs() - t0;
    t0 = agoraMs();
    JobImediato jb = montarJobImediato(todos, D, 9);
    const double msJob = agoraMs() - t0;
    t0 = agoraMs();
    EventoAtivo ev = montarEvento(50, 1, 0, "", todos, N);
    const double msEv = agoraMs() - t0;
    EstadoEventos st2(N);
    t0 = agoraMs();
    st2.aplicar(std::move(ev));
    const double msAp = agoraMs() - t0;
    std::printf("  evento de %zu UCs: área %.1f ms, job %.1f ms, bits %.1f ms, aplicar (T_GER) %.1f ms\n",
                todos.size(), msArea, msJob, msEv, msAp);
    CHECK(todos.size() == N);
    CHECK(msArea + msJob + msEv < 250.0);
    CHECK(msAp < 20.0);
}

int main() {
    testeNiveis();
    testeSelecao();
    testeTopologia();
    testeEventos();
    std::printf("\n%d verificações, %d falha(s)\n", checks, falhas);
    return falhas ? 1 : 0;
}

#include "topologia.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

namespace m5b {
namespace {

// Aleatórios determinísticos: mt19937 tem saída padronizada; evitamos as
// distribuições de <random>, cuja implementação varia entre bibliotecas.
inline double u01(std::mt19937& g) { return (g() + 0.5) / 4294967296.0; }

// Poisson por multiplicação de uniformes (Knuth); lambda <= ~30 aqui.
int poisson(std::mt19937& g, double lambda) {
    const double limite = std::exp(-lambda);
    double p = 1.0;
    int k = 0;
    do {
        ++k;
        p *= u01(g);
    } while (p > limite);
    return k - 1;
}

struct Fnv {
    uint64_t h = 1469598103934665603ULL;
    void byte(uint8_t b) { h ^= b; h *= 1099511628211ULL; }
    void u16(uint16_t v) { byte(v & 0xFF); byte(v >> 8); }
    void i32(int32_t v) {
        const uint32_t u = static_cast<uint32_t>(v);
        for (int i = 0; i < 4; ++i) byte((u >> (8 * i)) & 0xFF);
    }
};

}  // namespace

Topologia Topologia::gerar(uint32_t semente) {
    std::mt19937 rng(semente);
    Topologia t;
    t.semente_ = semente;

    // 1) forma gaussiana g(q) = exp(-d^2 / 2 sigma^2) no centro de cada quarteirão
    std::vector<double> g(kNumQuart);
    double somaG = 0;
    for (int qr = 0; qr < kQRows; ++qr)
        for (int qc = 0; qc < kQCols; ++qc) {
            const double dx = (qc + 0.5) * kQuartM - kCentroXM;
            const double dy = (qr + 0.5) * kQuartM - kCentroYM;
            const double v = std::exp(-(dx * dx + dy * dy) / (2.0 * kSigmaM * kSigmaM));
            g[idQuart(qc, qr)] = v;
            somaG += v;
        }
    // 2) calibração: E[total] = kNumQuart*lper + (lcen - lper)*somaG = kUCsAlvo
    t.lambdaCentral_ = kLambdaPeriferia + (kUCsAlvo - kNumQuart * kLambdaPeriferia) / somaG;
    std::vector<double> lam(kNumQuart);
    double lamMax = 0;
    for (int q = 0; q < kNumQuart; ++q) {
        lam[q] = kLambdaPeriferia + (t.lambdaCentral_ - kLambdaPeriferia) * g[q];
        lamMax = std::max(lamMax, lam[q]);
    }

    // 3) contagens de Poisson, limitadas a kMaxUCPorQuart
    std::vector<int> nq(kNumQuart);
    long total = 0;
    for (int q = 0; q < kNumQuart; ++q) {
        nq[q] = std::min(poisson(rng, lam[q]), kMaxUCPorQuart);
        total += nq[q];
    }
    // 4) ajuste fino para exatamente kUCsAlvo (aceitação proporcional a lambda)
    while (total != kUCsAlvo) {
        const int q = static_cast<int>(rng() % kNumQuart);
        if (u01(rng) * lamMax > lam[q]) continue;
        if (total < kUCsAlvo && nq[q] < kMaxUCPorQuart) { ++nq[q]; ++total; }
        else if (total > kUCsAlvo && nq[q] > 0) { --nq[q]; --total; }
    }

    // 5) posições dentro de cada quarteirão (decímetros)
    t.qInicio_.assign(kNumQuart + 1, 0);
    t.xd_.reserve(kUCsAlvo);
    t.yd_.reserve(kUCsAlvo);
    t.qDe_.reserve(kUCsAlvo);
    const int ladoDm = kQuartM * 10;
    for (int q = 0; q < kNumQuart; ++q) {
        t.qInicio_[q] = static_cast<uint32_t>(t.xd_.size());
        const int qc = q % kQCols, qr = q / kQCols;
        for (int i = 0; i < nq[q]; ++i) {
            t.xd_.push_back(qc * ladoDm + static_cast<int32_t>(rng() % ladoDm));
            t.yd_.push_back(qr * ladoDm + static_cast<int32_t>(rng() % ladoDm));
            t.qDe_.push_back(static_cast<uint16_t>(q));
        }
    }
    t.qInicio_[kNumQuart] = static_cast<uint32_t>(t.xd_.size());
    t.finalizar();
    return t;
}

void Topologia::finalizar() {
    for (int n = 0; n < kNumNiveis; ++n) {
        const Nivel nv = static_cast<Nivel>(n);
        contagem_[n].assign(numLadrilhos(nv), 0);
        for (int q = 0; q < kNumQuart; ++q) contagem_[n][ladrilhoDeQuart(nv, q)] += ucsNoQuarteirao(q);
        maxContagem_[n] = *std::max_element(contagem_[n].begin(), contagem_[n].end());
    }
    Fnv f;
    for (int q = 0; q < kNumQuart; ++q) f.u16(static_cast<uint16_t>(ucsNoQuarteirao(q)));
    for (size_t i = 0; i < xd_.size(); ++i) { f.i32(xd_[i]); f.i32(yd_[i]); }
    hash_ = f.h;
}

int Topologia::nosNaoVazios(Nivel n) const {
    int c = 0;
    for (int v : contagem_[static_cast<int>(n)]) c += (v > 0);
    return c;
}

std::string Topologia::hashHex(uint64_t h) {
    char b[24];
    std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(h));
    return b;
}

bool Topologia::salvarCSV(const std::string& caminho, std::string& erro) const {
    FILE* f = std::fopen(caminho.c_str(), "w");
    if (!f) { erro = "não foi possível criar " + caminho; return false; }
    std::fputs("idUC,x,y,quarteirao,trafo,alimentador,subestacao\n", f);
    for (uint32_t u = 0; u < numUCs(); ++u) {
        const int q = qDe_[u];
        std::fprintf(f, "%u,%d.%d,%d.%d,%d,%d,%d,%d\n", u, xd_[u] / 10, xd_[u] % 10, yd_[u] / 10,
                     yd_[u] % 10, q, ladrilhoDeQuart(Nivel::Trafo, q),
                     ladrilhoDeQuart(Nivel::Alimentador, q), ladrilhoDeQuart(Nivel::Subestacao, q));
    }
    const bool ok = (std::fflush(f) == 0);
    std::fclose(f);
    if (!ok) erro = "falha ao gravar " + caminho;
    return ok;
}

bool Topologia::carregarCSV(const std::string& caminho, Topologia& s, std::string& erro) {
    FILE* f = std::fopen(caminho.c_str(), "r");
    if (!f) { erro = "não foi possível abrir " + caminho; return false; }
    char linha[256];
    if (!std::fgets(linha, sizeof linha, f) ||
        std::strncmp(linha, "idUC,x,y,quarteirao,trafo,alimentador,subestacao", 46) != 0) {
        std::fclose(f);
        erro = "cabeçalho inválido";
        return false;
    }
    Topologia t;
    t.qInicio_.assign(kNumQuart + 1, 0);
    std::vector<int> nq(kNumQuart, 0);
    long esperado = 0, ultimoQ = -1;
    bool ok = true;
    long nl = 1;
    while (ok && std::fgets(linha, sizeof linha, f)) {
        ++nl;
        char* p = linha;
        char* fim = nullptr;
        const long id = std::strtol(p, &fim, 10);
        if (*fim != ',') { ok = false; break; }
        p = fim + 1;
        const double x = std::strtod(p, &fim);
        if (*fim != ',') { ok = false; break; }
        p = fim + 1;
        const double y = std::strtod(p, &fim);
        if (*fim != ',') { ok = false; break; }
        p = fim + 1;
        long v[4];
        for (int i = 0; i < 4 && ok; ++i) {
            v[i] = std::strtol(p, &fim, 10);
            if (fim == p || (i < 3 && *fim != ',')) ok = false;
            p = fim + 1;
        }
        if (!ok) break;
        const long q = v[0];
        if (id != esperado || q < 0 || q >= kNumQuart || q < ultimoQ || x < 0 || y < 0 ||
            x >= kLarguraM || y >= kAlturaM || v[1] != ladrilhoDeQuart(Nivel::Trafo, (int)q) ||
            v[2] != ladrilhoDeQuart(Nivel::Alimentador, (int)q) ||
            v[3] != ladrilhoDeQuart(Nivel::Subestacao, (int)q)) {
            ok = false;
            break;
        }
        // a UC deve estar dentro do quarteirão declarado
        const int32_t xd = static_cast<int32_t>(std::llround(x * 10)), yd = static_cast<int32_t>(std::llround(y * 10));
        if (xd / 1000 != q % kQCols || yd / 1000 != q / kQCols) { ok = false; break; }
        t.xd_.push_back(xd);
        t.yd_.push_back(yd);
        t.qDe_.push_back(static_cast<uint16_t>(q));
        ++nq[q];
        ultimoQ = q;
        ++esperado;
    }
    std::fclose(f);
    if (!ok) {
        erro = "cadastro inconsistente na linha " + std::to_string(nl);
        return false;
    }
    uint32_t acc = 0;
    for (int q = 0; q < kNumQuart; ++q) { t.qInicio_[q] = acc; acc += nq[q]; }
    t.qInicio_[kNumQuart] = acc;
    t.finalizar();
    s = std::move(t);
    return true;
}

}  // namespace m5b

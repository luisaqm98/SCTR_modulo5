#include "selecao.hpp"

#include <algorithm>
#include <cmath>

namespace m5b {

void Selecao::limpar() {
    std::fill(bits_.begin(), bits_.end(), 0);
    n_ = 0;
}

void Selecao::definirBase(int qc, int qr, bool v) {
    if (qc < 0 || qc >= kQCols || qr < 0 || qr >= kQRows) return;
    uint8_t& b = bits_[idQuart(qc, qr)];
    if ((b != 0) == v) return;
    b = v ? 1 : 0;
    n_ += v ? 1 : -1;
}

void Selecao::definirRetBase(const RetBase& r, bool v) {
    const int c0 = std::max(r.c0, 0), c1 = std::min(r.c1, kQCols);
    const int r0 = std::max(r.r0, 0), r1 = std::min(r.r1, kQRows);
    for (int qr = r0; qr < r1; ++qr)
        for (int qc = c0; qc < c1; ++qc) definirBase(qc, qr, v);
}

void Selecao::definirLadrilho(Nivel n, int tc, int tr, bool v) {
    const EspecNivel e = especNivel(n);
    if (tc < 0 || tc >= e.cols || tr < 0 || tr >= e.rows) return;
    definirRetBase(retBase(n, tc, tr), v);
}

void Selecao::definirRetLadrilhos(Nivel n, int tc0, int tr0, int tc1, int tr1, bool v) {
    const EspecNivel e = especNivel(n);
    if (tc0 > tc1) std::swap(tc0, tc1);
    if (tr0 > tr1) std::swap(tr0, tr1);
    tc0 = std::max(tc0, 0);
    tr0 = std::max(tr0, 0);
    tc1 = std::min(tc1, e.cols - 1);
    tr1 = std::min(tr1, e.rows - 1);
    if (tc0 > tc1 || tr0 > tr1) return;
    // Um único retângulo base cobre todos os ladrilhos do bloco.
    const RetBase a = retBase(n, tc0, tr0), b = retBase(n, tc1, tr1);
    definirRetBase({a.c0, a.r0, b.c1, b.r1}, v);
}

void Selecao::definirCirculo(double xm, double ym, double raioM, bool v) {
    const double r2 = raioM * raioM;
    for (int qr = 0; qr < kQRows; ++qr) {
        const double cy = (qr + 0.5) * kQuartM;
        for (int qc = 0; qc < kQCols; ++qc) {
            const double cx = (qc + 0.5) * kQuartM;
            const double dx = cx - xm, dy = cy - ym;
            if (dx * dx + dy * dy <= r2) definirBase(qc, qr, v);
        }
    }
}

EstadoLadrilho Selecao::estado(Nivel n, int tc, int tr) const {
    const RetBase r = retBase(n, tc, tr);
    int marcados = 0;
    for (int qr = r.r0; qr < r.r1; ++qr) {
        const uint8_t* linha = &bits_[idQuart(0, qr)];
        for (int qc = r.c0; qc < r.c1; ++qc) marcados += linha[qc];
    }
    if (marcados == 0) return EstadoLadrilho::Vazio;
    return marcados == r.area() ? EstadoLadrilho::Total : EstadoLadrilho::Parcial;
}

std::vector<uint16_t> Selecao::quarteiroes() const {
    std::vector<uint16_t> out;
    out.reserve(static_cast<size_t>(n_));
    for (int q = 0; q < kNumQuart; ++q)
        if (bits_[q]) out.push_back(static_cast<uint16_t>(q));
    return out;
}

}  // namespace m5b

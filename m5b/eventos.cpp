#include "eventos.hpp"

#include <algorithm>
#include <cmath>

namespace m5b {

ListaUCs ucsNoCirculo(const Topologia& t, double x, double y, double raio) {
    ListaUCs out;
    if (raio < 0) return out;
    const double r2 = raio * raio;
    const int c0 = std::max(0, static_cast<int>(std::floor((x - raio) / kQuartM)));
    const int c1 = std::min(kQCols - 1, static_cast<int>(std::floor((x + raio) / kQuartM)));
    const int r0 = std::max(0, static_cast<int>(std::floor((y - raio) / kQuartM)));
    const int r1 = std::min(kQRows - 1, static_cast<int>(std::floor((y + raio) / kQuartM)));
    for (int qr = r0; qr <= r1; ++qr) {
        for (int qc = c0; qc <= c1; ++qc) {
            // descarta o quarteirão se o ponto mais próximo dele já está fora do raio
            const double xmin = qc * double(kQuartM), ymin = qr * double(kQuartM);
            const double nx = std::min(std::max(x, xmin), xmin + kQuartM);
            const double ny = std::min(std::max(y, ymin), ymin + kQuartM);
            if ((nx - x) * (nx - x) + (ny - y) * (ny - y) > r2) continue;
            const int q = idQuart(qc, qr);
            const uint32_t a = t.primeiraUC(q), b = a + t.ucsNoQuarteirao(q);
            for (uint32_t u = a; u < b; ++u) {
                const double dx = t.x(u) - x, dy = t.y(u) - y;
                if (dx * dx + dy * dy <= r2) out.push_back(u);
            }
        }
    }
    return out;   // quarteirões visitados em ordem crescente de id => já ordenado
}

ListaUCs ucsNosQuarteiroes(const Topologia& t, const std::vector<uint16_t>& qs) {
    ListaUCs out;
    for (uint16_t q : qs) {
        const uint32_t a = t.primeiraUC(q), b = a + t.ucsNoQuarteirao(q);
        for (uint32_t u = a; u < b; ++u) out.push_back(u);
    }
    return out;
}

ListaUCs amostrarUCs(const ListaUCs& ucs, double p, std::mt19937& rng) {
    if (p >= 1.0) return ucs;
    ListaUCs out;
    if (p <= 0.0) return out;
    out.reserve(static_cast<size_t>(ucs.size() * p * 1.1) + 8);
    for (uint32_t u : ucs)
        if ((rng() + 0.5) / 4294967296.0 < p) out.push_back(u);
    return out;
}

EventoAtivo montarEvento(uint32_t id, uint8_t codigo, int64_t tMs, std::string descricao,
                         ListaUCs ucs, uint32_t nUCsTotal) {
    EventoAtivo ev;
    ev.id = id;
    ev.codigo = codigo;
    ev.tCriacaoMs = tMs;
    ev.descricao = std::move(descricao);
    ev.bits.assign((nUCsTotal + 63) / 64, 0);
    for (uint32_t u : ucs) ev.bits[u >> 6] |= (1ULL << (u & 63));
    ev.ucs = std::make_shared<const ListaUCs>(std::move(ucs));
    return ev;
}

void EstadoEventos::aplicar(EventoAtivo ev) {
    for (uint32_t u : *ev.ucs) {
        dono_[u] = ev.id;
        codigo_[u] = ev.codigo;
    }
    eventos_.push_back(std::move(ev));
}

bool EstadoEventos::remover(uint32_t id) {
    auto it = std::find_if(eventos_.begin(), eventos_.end(),
                           [id](const EventoAtivo& e) { return e.id == id; });
    if (it == eventos_.end()) return false;
    EventoAtivo morto = std::move(*it);
    eventos_.erase(it);
    for (uint32_t u : *morto.ucs) {
        if (dono_[u] != id) continue;       // outro evento mais recente já mandava
        dono_[u] = 0;
        codigo_[u] = 0;
        for (size_t i = eventos_.size(); i-- > 0;) {   // mais recente primeiro
            if (eventos_[i].contem(u)) {
                dono_[u] = eventos_[i].id;
                codigo_[u] = eventos_[i].codigo;
                break;
            }
        }
    }
    return true;
}

JobImediato montarJobImediato(const ListaUCs& ucs, int dispMs, uint32_t semente) {
    JobImediato j;
    j.dispMs = std::max(0, dispMs);
    const uint32_t buckets = static_cast<uint32_t>(j.dispMs) + 1;
    std::mt19937 rng(semente);
    std::vector<uint32_t> atraso(ucs.size());
    j.desl.assign(buckets + 1, 0);
    for (size_t i = 0; i < ucs.size(); ++i) {
        atraso[i] = rng() % buckets;
        ++j.desl[atraso[i] + 1];
    }
    for (uint32_t k = 0; k < buckets; ++k) j.desl[k + 1] += j.desl[k];
    j.ucs.resize(ucs.size());
    std::vector<uint32_t> cursor(j.desl.begin(), j.desl.end() - 1);
    for (size_t i = 0; i < ucs.size(); ++i) j.ucs[cursor[atraso[i]]++] = ucs[i];
    return j;
}

RodaPeriodica::RodaPeriodica(uint32_t nUCs, int periodoMs, uint32_t semente)
    : periodoMs_(std::max(1, periodoMs)), fase_(nUCs), off_(periodoMs_ + 1, 0), lista_(nUCs) {
    std::mt19937 rng(semente);
    for (uint32_t u = 0; u < nUCs; ++u) {
        fase_[u] = static_cast<int32_t>(rng() % periodoMs_);
        ++off_[fase_[u] + 1];
    }
    for (int k = 0; k < periodoMs_; ++k) off_[k + 1] += off_[k];
    std::vector<uint32_t> cursor(off_.begin(), off_.end() - 1);
    for (uint32_t u = 0; u < nUCs; ++u) lista_[cursor[fase_[u]]++] = u;
}

}  // namespace m5b

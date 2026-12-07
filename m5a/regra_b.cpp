#include "regra_b.hpp"

#include <algorithm>
#include <cmath>

namespace m5a {
using namespace m5b;

namespace {
inline int teto(double v) { return static_cast<int>(std::ceil(v - 1e-9)); }
constexpr Nivel kNivelDe[3] = {Nivel::Trafo, Nivel::Alimentador, Nivel::Subestacao};
}  // namespace

RegraB::RegraB(const Topologia& topo, const ParamsRegras& p, SaidaB& saida, std::atomic<uint32_t>& proxId)
    : topo_(topo), p_(p), saida_(saida), proxId_(proxId) {
    for (int L = 0; L < 3; ++L) {
        nNos_[L] = numLadrilhos(kNivelDe[L]);
        nf_[L].assign(static_cast<size_t>(nNos_[L]), 0);
    }
    // Nf = filhos EXISTENTES (nós vazios foram descartados do cadastro)
    for (int q = 0; q < kNumQuart; ++q)
        if (topo.ucsNoQuarteirao(q) > 0) ++nf_[0][static_cast<size_t>(ladrilhoDeQuart(Nivel::Trafo, q))];
    for (int t = 0; t < nNos_[0]; ++t)
        if (topo.contagemId(Nivel::Trafo, t) > 0) ++nf_[1][static_cast<size_t>(paiDe(0, t))];
    for (int f = 0; f < nNos_[1]; ++f)
        if (topo.contagemId(Nivel::Alimentador, f) > 0) ++nf_[2][static_cast<size_t>(paiDe(1, f))];
    emUso_.reserve(1 << 14);
    tmp_.reserve(64);
}

int RegraB::paiDe(int L, int node) const {
    // L = 0: trafo -> alimentador (4x4 trafos);  L = 1: alimentador -> subestação (4x4 alimentadores)
    const EspecNivel filho = especNivel(kNivelDe[L]);
    const EspecNivel pai = especNivel(kNivelDe[L + 1]);
    const int lado = (L == 0) ? kTrafoPorAlim : kAlimPorSubest;
    const int c = node % filho.cols, r = node / filho.cols;
    return (r / lado) * pai.cols + (c / lado);
}

int RegraB::limAtiv(int Nf) const { return std::min(Nf, std::max(2, teto(p_.xAtiv * Nf))); }
int RegraB::limEnc(int Nf) const { return teto(p_.xEnc * Nf); }

const RegraB::No* RegraB::acharNo(int L, int cod, int node) const {
    auto it = nos_[L].find(chave(cod, node, nNos_[L]));
    return it == nos_[L].end() ? nullptr : &it->second;
}

int RegraB::estado(int nivel, int codigo, int no) const {
    const No* n = acharNo(nivel - 2, codigo, no);
    return n ? n->estado : 0;
}

void RegraB::registrarLatencia(int64_t trigUs, int64_t agoraUs) {
    if (trigUs <= 0) return;
    const int64_t lat = agoraUs - trigUs;
    if (lat > maxLatUs_.load(std::memory_order_relaxed)) maxLatUs_.store(lat, std::memory_order_relaxed);
}

void RegraB::marcarSujo(int L, int cod, int node) {
    No& n = no(L, cod, node);
    if (!n.sujo) {
        n.sujo = 1;
        sujos_[L].push_back(chave(cod, node, nNos_[L]));
    }
}

// Ids dos filhos EXISTENTES do nó: nível 0 -> quarteirões; nível 1 -> trafos; nível 2 -> alimentadores.
void RegraB::filhos(int L, int node, std::vector<uint32_t>& out) const {
    out.clear();
    const EspecNivel e = especNivel(kNivelDe[L]);
    const int tc = node % e.cols, tr = node / e.cols;
    if (L == 0) {
        const RetBase r = retBase(Nivel::Trafo, tc, tr);
        for (int qr = r.r0; qr < r.r1; ++qr)
            for (int qc = r.c0; qc < r.c1; ++qc)
                if (topo_.ucsNoQuarteirao(idQuart(qc, qr)) > 0) out.push_back(static_cast<uint32_t>(idQuart(qc, qr)));
    } else {
        const EspecNivel ef = especNivel(kNivelDe[L - 1]);
        const int lado = (L == 1) ? kTrafoPorAlim : kAlimPorSubest;   // filhos por lado
        const int c0 = tc * lado, r0 = tr * lado;
        for (int r = r0; r < std::min(r0 + lado, ef.rows); ++r)
            for (int c = c0; c < std::min(c0 + lado, ef.cols); ++c) {
                const int id = r * ef.cols + c;
                if (topo_.contagemId(kNivelDe[L - 1], id) > 0) out.push_back(static_cast<uint32_t>(id));
            }
    }
}

void RegraB::evento(const EvNo& e) {
    const uint32_t k = static_cast<uint32_t>(e.codigo) * kNumQuart + e.q;
    const int tn = ladrilhoDeQuart(Nivel::Trafo, e.q);
    if (e.tipo == 0) {
        q1_[k] = FilhoQ{e.idAlarme, 1};
        No& n = no(0, e.codigo, tn);
        ++n.cont;
        n.tTrigUs = e.chegadaUs;
        marcarSujo(0, e.codigo, tn);
    } else {
        auto it = q1_.find(k);
        if (it == q1_.end() || it->second.id != e.idAlarme) return;   // evento antigo/duplicado
        q1_.erase(it);
        No& n = no(0, e.codigo, tn);
        if (n.cont > 0) --n.cont;
        n.tTrigUs = e.chegadaUs;
        marcarSujo(0, e.codigo, tn);
    }
}

void RegraB::absorverFilhos(int L, int cod, int node, std::vector<uint32_t>& ids, bool& houveNovo) {
    ids.clear();
    houveNovo = false;
    filhos(L, node, tmp_);
    for (uint32_t f : tmp_) {
        if (L == 0) {
            auto it = q1_.find(static_cast<uint32_t>(cod) * kNumQuart + f);
            if (it == q1_.end()) continue;
            ids.push_back(it->second.id);
            if (it->second.estado == 1) {
                it->second.estado = 2;
                saida_.comando(CmdA{static_cast<uint16_t>(f), static_cast<uint8_t>(cod), 0});
                houveNovo = true;
            }
        } else {
            auto it = nos_[L - 1].find(chave(cod, static_cast<int>(f), nNos_[L - 1]));
            if (it == nos_[L - 1].end() || it->second.estado == 0) continue;
            ids.push_back(it->second.id);
            if (it->second.estado == 1) { it->second.estado = 2; houveNovo = true; }
        }
    }
}

void RegraB::emitir(int L, int cod, int node, const No& n, Emissao e, const std::vector<uint32_t>& ids, int64_t agoraUs) {
    MsgAlarme m;
    m.regra = 'B';
    m.nivel = static_cast<uint8_t>(L + 2);
    m.codigo = static_cast<uint8_t>(cod);
    m.estado = static_cast<uint8_t>(e);
    m.idAlarme = n.id;
    m.idNo = static_cast<uint32_t>(node);
    m.tsMs = agoraUs / 1000;
    m.tEnfUs = agoraUs;
    m.nAfet = 0;
    m.nTotal = 0;
    const EspecNivel esp = especNivel(kNivelDe[L]);
    const RetBase r = retBase(kNivelDe[L], node % esp.cols, node / esp.cols);   // centro do nó (m)
    m.x = (r.c0 + r.c1) * 0.5 * kQuartM;
    m.y = (r.r0 + r.r1) * 0.5 * kQuartM;
    unsigned k = 0;
    if (e != Emissao::Encerrado)
        for (uint32_t id : ids)
            if (k < static_cast<unsigned>(kMaxIds)) m.ids[k++] = id;
    m.nIds = static_cast<uint16_t>(k);
    saida_.alarme(m);
}

void RegraB::ativar(int L, int cod, int node, int64_t agoraUs) {
    No& n = no(L, cod, node);
    n.id = proxId_.fetch_add(1, std::memory_order_relaxed);
    n.estado = 1;
    n.contEmit = n.cont;
    n.tEmitMs = agoraUs / 1000;
    std::vector<uint32_t> ids;
    bool novo;
    absorverFilhos(L, cod, node, ids, novo);
    emitir(L, cod, node, n, Emissao::Ativo, ids, agoraUs);
    emUso_.push_back((static_cast<uint64_t>(L) << 32) | chave(cod, node, nNos_[L]));
    ++ativacoes_[L];
    registrarLatencia(n.tTrigUs, agoraUs);
    if (L < 2) {   // o novo alarme conta como filho alarmado do nível acima
        const int p = paiDe(L, node);
        No& pn = no(L + 1, cod, p);
        ++pn.cont;
        pn.tTrigUs = n.tTrigUs;
        marcarSujo(L + 1, cod, p);
    }
}

void RegraB::encerrar(int L, int cod, int node, int64_t agoraUs) {
    No& n = no(L, cod, node);
    static const std::vector<uint32_t> vazio;
    emitir(L, cod, node, n, Emissao::Encerrado, vazio, agoraUs);
    registrarLatencia(n.tTrigUs, agoraUs);
    // filhos ainda alarmados voltam a ATIVO (TA4) e são reemitidos
    filhos(L, node, tmp_);
    const std::vector<uint32_t> fl = tmp_;
    for (uint32_t f : fl) {
        if (L == 0) {
            auto it = q1_.find(static_cast<uint32_t>(cod) * kNumQuart + f);
            if (it != q1_.end() && it->second.estado == 2) {
                it->second.estado = 1;
                saida_.comando(CmdA{static_cast<uint16_t>(f), static_cast<uint8_t>(cod), 1});
            }
        } else {
            auto it = nos_[L - 1].find(chave(cod, static_cast<int>(f), nNos_[L - 1]));
            if (it != nos_[L - 1].end() && it->second.estado == 2) {
                it->second.estado = 1;
                it->second.contEmit = it->second.cont;
                it->second.tEmitMs = agoraUs / 1000;
                std::vector<uint32_t> ids;
                bool novo;
                absorverFilhos(L - 1, cod, static_cast<int>(f), ids, novo);   // lista os filhos do filho
                emitir(L - 1, cod, static_cast<int>(f), it->second, Emissao::Ativo, ids, agoraUs);
            }
        }
    }
    // remove da lista de abertos
    const uint64_t k = (static_cast<uint64_t>(L) << 32) | chave(cod, node, nNos_[L]);
    auto pos = std::find(emUso_.begin(), emUso_.end(), k);
    if (pos != emUso_.end()) { *pos = emUso_.back(); emUso_.pop_back(); }
    n.estado = 0;
    n.id = 0;
    if (L < 2) {
        const int p = paiDe(L, node);
        No& pn = no(L + 1, cod, p);
        if (pn.cont > 0) --pn.cont;
        pn.tTrigUs = n.tTrigUs;
        marcarSujo(L + 1, cod, p);
    }
}

void RegraB::avaliar(int L, int cod, int node, int64_t agoraUs) {
    const int Nf = nf(L, node);
    if (Nf < 2) return;
    No& n = no(L, cod, node);
    if (n.estado == 0) {
        if (n.cont >= limAtiv(Nf)) ativar(L, cod, node, agoraUs);        // TA1 (regra B)
        return;
    }
    if (n.cont < limEnc(Nf)) {                                           // TA5
        encerrar(L, cod, node, agoraUs);
        return;
    }
    // alarme mantido: filhos novos também são absorvidos; ATUALIZADO se os filhos mudaram (TA2)
    std::vector<uint32_t> ids;
    bool novo;
    absorverFilhos(L, cod, node, ids, novo);
    if (n.estado == 1 && (novo || n.cont != n.contEmit)) {
        emitir(L, cod, node, n, Emissao::Atualizado, ids, agoraUs);
        n.contEmit = n.cont;
        n.tEmitMs = agoraUs / 1000;
    }
}

void RegraB::ciclo(int64_t agoraUs) {
    for (int L = 0; L < 3; ++L) {
        std::vector<uint32_t> lista;
        lista.swap(sujos_[L]);
        for (uint32_t k : lista) {
            const int c = static_cast<int>(k) / nNos_[L], nodeId = static_cast<int>(k) % nNos_[L];
            no(L, c, nodeId).sujo = 0;
        }
        for (uint32_t k : lista) avaliar(L, static_cast<int>(k) / nNos_[L], static_cast<int>(k) % nNos_[L], agoraUs);
        // descarta entradas ociosas (evita crescimento com códigos de ruído)
        for (uint32_t k : lista) {
            auto it = nos_[L].find(k);
            if (it != nos_[L].end() && it->second.estado == 0 && it->second.cont == 0 && !it->second.sujo) nos_[L].erase(it);
        }
    }
    // reenvio periódico (RC-08) dos alarmes B ATIVO não absorvidos
    const int64_t tMs = agoraUs / 1000;
    std::vector<uint32_t> ids;
    bool novo;
    for (uint64_t k : emUso_) {
        const int L = static_cast<int>(k >> 32);
        const uint32_t ch = static_cast<uint32_t>(k & 0xFFFFFFFFu);
        No& n = nos_[L][ch];
        if (n.estado != 1 || tMs - n.tEmitMs < p_.heartbeatMs) continue;
        const int c = static_cast<int>(ch) / nNos_[L], nodeId = static_cast<int>(ch) % nNos_[L];
        absorverFilhos(L, c, nodeId, ids, novo);
        emitir(L, c, nodeId, n, Emissao::Atualizado, ids, agoraUs);
        n.tEmitMs = tMs;
    }
}

}  // namespace m5a

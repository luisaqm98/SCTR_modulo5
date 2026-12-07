#include "regra_a.hpp"

#include <algorithm>
#include <cmath>

namespace m5a {
using namespace m5b;

namespace {
constexpr uint16_t kMascara = 0x7FFF;   // bits da contagem
constexpr uint16_t kNaLista = 0x8000;   // célula presente em celulas_
constexpr size_t kMaxCelulas = 1u << 20;
inline int teto(double v) { return static_cast<int>(std::ceil(v - 1e-9)); }
inline size_t celula(int cod, int q) { return static_cast<size_t>(cod) * kNumQuart + static_cast<size_t>(q); }
}  // namespace

RegraA::RegraA(const Topologia& topo, const ParamsRegras& p, SaidaA& saida, std::atomic<uint32_t>& proxId)
    : topo_(topo),
      p_(p),
      saida_(saida),
      proxId_(proxId),
      cnt_(static_cast<size_t>(kMaxCodigos) * kNumQuart, 0),
      slot_(static_cast<size_t>(kMaxCodigos) * kNumQuart, 0),
      codUC_(topo.numUCs(), 0),
      tsUC_(topo.numUCs(), 0),
      nlim_(kNumQuart, 255),
      nenc_(kNumQuart, 0),
      pool_(static_cast<size_t>(kMaxAlarmesA) + 1) {
    livres_.reserve(kMaxAlarmesA);
    for (int s = kMaxAlarmesA; s >= 1; --s) livres_.push_back(static_cast<uint16_t>(s));
    emUso_.reserve(kMaxAlarmesA);
    celulas_.reserve(kMaxCelulas);
    for (int q = 0; q < kNumQuart; ++q) {
        const int nq = topo.ucsNoQuarteirao(q);
        if (nq == 0) continue;   // quarteirão vazio nunca gera alarme
        // Nlim = min(Nq, max(Nmin, ceil(pAtiv*Nq)));  Nenc = max(1, ceil(pEnc*Nq))
        nlim_[q] = static_cast<uint8_t>(std::min(nq, std::max(p.nMin, teto(p.pAtiv * nq))));
        nenc_[q] = static_cast<uint8_t>(std::max(1, teto(p.pEnc * nq)));
    }
}

int RegraA::contagem(int codigo, int q) const { return cnt_[celula(codigo, q)] & kMascara; }

EstadoAlarme RegraA::estado(int codigo, int q) const {
    const uint16_t s = slot_[celula(codigo, q)];
    return s ? pool_[s].estado : EstadoAlarme::Nenhum;
}

void RegraA::registrarLatencia(int64_t chegadaUs, int64_t agoraUs) {
    const int64_t lat = agoraUs - chegadaUs;
    if (lat > maxLatUs_.load(std::memory_order_relaxed)) maxLatUs_.store(lat, std::memory_order_relaxed);
}

void RegraA::processar(const PacoteTel& pk, int64_t agoraUs) {
    const uint32_t uc = pk.uc;
    const uint8_t cod = pk.codigo;
    const uint8_t velho = codUC_[uc];
    const int64_t tMs = pk.chegadaUs / 1000;
    if (velho == cod) {                       // mesmo estado: só renova a janela
        if (cod) tsUC_[uc] = tMs;
        return;
    }
    const int q = topo_.quarteiraoDe(uc);
    if (velho) {
        codUC_[uc] = 0;
        decrementar(velho, q, pk.chegadaUs, agoraUs);
    }
    if (cod) {
        codUC_[uc] = cod;
        tsUC_[uc] = tMs;
        incrementar(cod, q, pk.chegadaUs, agoraUs);
    }
}

void RegraA::incrementar(int cod, int q, int64_t chegadaUs, int64_t agoraUs) {
    const size_t cel = celula(cod, q);
    uint16_t& c = cnt_[cel];
    if (!(c & kNaLista)) {
        if (celulas_.size() < celulas_.capacity()) {
            celulas_.push_back(static_cast<uint32_t>(cel));
            c |= kNaLista;
        } else {
            ++celulasPerdidas_;   // sem espaço para vigiar a expiração (não ocorre na prática)
        }
    }
    c = static_cast<uint16_t>((c & kNaLista) | ((c & kMascara) + 1));
    const int n = c & kMascara;
    const uint16_t s = slot_[cel];
    if (s == 0) {
        if (n >= nlim_[q]) ativar(cod, q, cel, chegadaUs, agoraUs);
    } else {
        pool_[s].sujo = 1;   // conjunto mudou (vale para ATIVO; para ABSORVIDO só se a opção estiver ligada)
    }
}

void RegraA::decrementar(int cod, int q, int64_t chegadaUs, int64_t agoraUs) {
    const size_t cel = celula(cod, q);
    uint16_t& c = cnt_[cel];
    if ((c & kMascara) == 0) return;   // inconsistência impossível; protege contra underflow
    c = static_cast<uint16_t>((c & kNaLista) | ((c & kMascara) - 1));
    const int n = c & kMascara;
    const uint16_t s = slot_[cel];
    if (s == 0) return;
    if (n < nenc_[q]) encerrar(s, n, chegadaUs, agoraUs);          // TA5 (ativo) / TA6 (absorvido)
    else pool_[s].sujo = 1;
}

void RegraA::ativar(int cod, int q, size_t cel, int64_t chegadaUs, int64_t agoraUs) {   // TA1
    if (livres_.empty()) { ++alarmesPerdidos_; return; }
    const uint16_t s = livres_.back();
    livres_.pop_back();
    AlarmeA& a = pool_[s];
    a.id = proxId_.fetch_add(1, std::memory_order_relaxed);
    a.q = static_cast<uint16_t>(q);
    a.codigo = static_cast<uint8_t>(cod);
    a.estado = EstadoAlarme::Ativo;
    a.sujo = 0;
    a.tEmitMs = agoraUs / 1000;
    a.pos = static_cast<uint32_t>(emUso_.size());
    emUso_.push_back(s);
    slot_[cel] = s;
    emitir(a, Emissao::Ativo, agoraUs, chegadaUs);
    EvNo ev{chegadaUs, a.id, a.q, a.codigo, 0};
    saida_.evento(ev);
    registrarLatencia(chegadaUs, agoraUs);
}

void RegraA::encerrar(uint16_t s, int n, int64_t chegadaUs, int64_t agoraUs) {
    AlarmeA& a = pool_[s];
    MsgAlarme m;
    m.regra = 'A';
    m.nivel = 1;
    m.codigo = a.codigo;
    m.estado = static_cast<uint8_t>(Emissao::Encerrado);
    m.idAlarme = a.id;
    m.idNo = a.q;
    m.tsMs = agoraUs / 1000;
    m.tEnfUs = agoraUs;
    m.nAfet = static_cast<uint16_t>(n);
    m.nTotal = static_cast<uint16_t>(topo_.ucsNoQuarteirao(a.q));
    m.nIds = 0;
    const int qc = a.q % kQCols, qr = a.q / kQCols;
    m.x = (qc + 0.5) * kQuartM;
    m.y = (qr + 0.5) * kQuartM;
    saida_.alarme(m);
    EvNo ev{chegadaUs ? chegadaUs : agoraUs, a.id, a.q, a.codigo, 1};
    saida_.evento(ev);
    if (chegadaUs) registrarLatencia(chegadaUs, agoraUs);
    // libera o slot
    const uint32_t pos = a.pos;
    const uint16_t ultimo = emUso_.back();
    emUso_[pos] = ultimo;
    pool_[ultimo].pos = pos;
    emUso_.pop_back();
    slot_[celula(a.codigo, a.q)] = 0;
    a.estado = EstadoAlarme::Nenhum;
    livres_.push_back(s);
}

void RegraA::emitir(const AlarmeA& a, Emissao e, int64_t agoraUs, int64_t /*chegadaUs*/) {
    MsgAlarme m;
    m.regra = 'A';
    m.nivel = 1;
    m.codigo = a.codigo;
    m.estado = static_cast<uint8_t>(e);
    m.idAlarme = a.id;
    m.idNo = a.q;
    m.tsMs = agoraUs / 1000;
    m.tEnfUs = agoraUs;
    m.nTotal = static_cast<uint16_t>(topo_.ucsNoQuarteirao(a.q));
    // todas as UCs do conjunto no instante da emissão (RC-04)
    const uint32_t ini = topo_.primeiraUC(a.q), fim = ini + static_cast<uint32_t>(m.nTotal);
    unsigned n = 0;
    double sx = 0, sy = 0;
    for (uint32_t u = ini; u < fim; ++u) {
        if (codUC_[u] != a.codigo) continue;
        m.ids[n++] = u;
        sx += topo_.x(u);
        sy += topo_.y(u);
    }
    m.nIds = static_cast<uint16_t>(n);
    m.nAfet = static_cast<uint16_t>(n);
    const int qc = a.q % kQCols, qr = a.q / kQCols;
    m.x = n ? sx / n : (qc + 0.5) * kQuartM;
    m.y = n ? sy / n : (qr + 0.5) * kQuartM;
    saida_.alarme(m);
}

void RegraA::aplicar(const CmdA& cmd, int64_t agoraUs) {
    const uint16_t s = slot_[celula(cmd.codigo, cmd.q)];
    if (s == 0) return;   // o alarme já foi encerrado
    AlarmeA& a = pool_[s];
    if (cmd.tipo == 0) {                                   // TA3: ATIVO -> ABSORVIDO (sem pacote próprio)
        if (a.estado == EstadoAlarme::Ativo) a.estado = EstadoAlarme::Absorvido;
    } else if (a.estado == EstadoAlarme::Absorvido) {      // TA4: ABSORVIDO -> ATIVO, emite ATIVO
        a.estado = EstadoAlarme::Ativo;
        a.sujo = 0;
        a.tEmitMs = agoraUs / 1000;
        emitir(a, Emissao::Ativo, agoraUs, 0);
    }
}

void RegraA::ciclo(int64_t agoraUs) {
    const int64_t tMs = agoraUs / 1000;
    // 1) expiração das janelas de Tjan: só nas células com contagem > 0
    for (size_t i = 0; i < celulas_.size();) {
        const size_t cel = celulas_[i];
        const int cod = static_cast<int>(cel / kNumQuart), q = static_cast<int>(cel % kNumQuart);
        if (cnt_[cel] & kMascara) {
            const uint32_t ini = topo_.primeiraUC(q), fim = ini + static_cast<uint32_t>(topo_.ucsNoQuarteirao(q));
            for (uint32_t u = ini; u < fim; ++u) {
                if (codUC_[u] == cod && tMs - tsUC_[u] > p_.tJanMs) {
                    codUC_[u] = 0;
                    ++expiradas_;
                    decrementar(cod, q, 0, agoraUs);
                }
            }
        }
        if ((cnt_[cel] & kMascara) == 0) {   // célula esgotada: sai da lista
            cnt_[cel] = 0;
            celulas_[i] = celulas_.back();
            celulas_.pop_back();
        } else {
            ++i;
        }
    }
    // 2) ATUALIZADO (<= 1 por Tav) e reenvio periódico (RC-08) dos alarmes ATIVO não absorvidos.
    //    Alarmes ABSORVIDOS só atualizam a lista se atualizarAbsorvidos estiver ligado.
    for (size_t i = 0; i < emUso_.size(); ++i) {
        AlarmeA& a = pool_[emUso_[i]];
        bool emite = false;
        if (a.estado == EstadoAlarme::Ativo) emite = a.sujo || tMs - a.tEmitMs >= p_.heartbeatMs;
        else if (a.estado == EstadoAlarme::Absorvido) emite = p_.atualizarAbsorvidos && a.sujo;
        if (!emite) continue;
        emitir(a, Emissao::Atualizado, agoraUs, 0);   // TA2
        a.sujo = 0;
        a.tEmitMs = tMs;
    }
}

}  // namespace m5a

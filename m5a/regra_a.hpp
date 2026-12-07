#pragma once
// Regra A (RC-03, RC-04): concentração geográfica de pacotes com o mesmo código.
//
// Para cada (código, quarteirão) conta as UCs distintas cujo último pacote tem esse
// código e chegou há menos de Tjan.  Ativa o alarme de nível 1 quando n >= Nlim e o
// encerra quando n < Nenc.  Uma UC tem UM código vigente: um pacote com outro código
// (inclusive 0) a remove do conjunto do código anterior.
//
// Classe de thread única (T_A).  Sem alocação dinâmica depois do construtor (RP-04).
#include <atomic>
#include <cstdint>
#include <vector>

#include "tipos.hpp"
#include "topologia.hpp"

namespace m5a {

enum class EstadoAlarme : uint8_t { Nenhum = 0, Ativo = 1, Absorvido = 2 };

class RegraA {
public:
    RegraA(const m5b::Topologia& topo, const ParamsRegras& p, SaidaA& saida,
           std::atomic<uint32_t>& proxIdAlarme);

    void processar(const PacoteTel& pk, int64_t agoraUs);   // um pacote validado de Q1
    void aplicar(const CmdA& cmd, int64_t agoraUs);         // comando da regra B (absorver/liberar)
    void ciclo(int64_t agoraUs);                            // a cada Tav: expiração, ATUALIZADO, heartbeat

    // Consultas (testes e monitor)
    int contagem(int codigo, int q) const;
    EstadoAlarme estado(int codigo, int q) const;
    int alarmesAbertos() const { return static_cast<int>(emUso_.size()); }
    int limiarAtivacao(int q) const { return nlim_[q]; }
    int limiarEncerramento(int q) const { return nenc_[q]; }
    uint64_t expiradas() const { return expiradas_; }
    uint64_t alarmesPerdidos() const { return alarmesPerdidos_; }
    uint64_t celulasPerdidas() const { return celulasPerdidas_; }
    int64_t maxLatenciaUs() const { return maxLatUs_.load(std::memory_order_relaxed); }

private:
    struct AlarmeA {
        uint32_t id = 0;
        uint32_t pos = 0;       // posição em emUso_
        int64_t tEmitMs = 0;
        uint16_t q = 0;
        uint8_t codigo = 0;
        EstadoAlarme estado = EstadoAlarme::Nenhum;
        uint8_t sujo = 0;       // o conjunto mudou desde a última emissão
    };

    void incrementar(int cod, int q, int64_t chegadaUs, int64_t agoraUs);
    void decrementar(int cod, int q, int64_t chegadaUs, int64_t agoraUs);
    void ativar(int cod, int q, size_t cel, int64_t chegadaUs, int64_t agoraUs);
    void encerrar(uint16_t slot, int n, int64_t chegadaUs, int64_t agoraUs);
    void emitir(const AlarmeA& a, Emissao e, int64_t agoraUs, int64_t chegadaUs);
    void registrarLatencia(int64_t chegadaUs, int64_t agoraUs);

    const m5b::Topologia& topo_;
    ParamsRegras p_;
    SaidaA& saida_;
    std::atomic<uint32_t>& proxId_;

    std::vector<uint16_t> cnt_;        // [codigo*kNumQuart + q]: bits 0-14 = contagem, bit 15 = na lista de células
    std::vector<uint16_t> slot_;       // [codigo*kNumQuart + q]: 0 = sem alarme, senão índice em pool_
    std::vector<uint8_t> codUC_;       // código vigente de cada UC (0 = normal)
    std::vector<int64_t> tsUC_;        // ms de chegada do último pacote com esse código
    std::vector<uint8_t> nlim_, nenc_; // limiares por quarteirão
    std::vector<AlarmeA> pool_;        // slots 1..kMaxAlarmesA
    std::vector<uint16_t> livres_;     // pilha de slots livres
    std::vector<uint16_t> emUso_;      // slots em uso (lista densa)
    std::vector<uint32_t> celulas_;    // células (código,q) com contagem > 0, para expirar janelas

    uint64_t expiradas_ = 0, alarmesPerdidos_ = 0, celulasPerdidas_ = 0;
    std::atomic<int64_t> maxLatUs_{0};
};

}  // namespace m5a

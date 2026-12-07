#pragma once
// Regra B (RC-05, RC-06): escalonamento hierárquico de causa raiz.
//
// Sobe de baixo para cima (trafo -> alimentador -> subestação) em UMA passada a cada Tav.
// Para cada nó com Nf >= 2 filhos existentes, o alarme (código, nó) é ativado quando o
// número de filhos com alarme ATIVO ou ABSORVIDO é >= min(Nf, max(2, ceil(X*Nf))), e
// encerrado quando é < ceil(Xenc*Nf).  Ao ativar, os filhos viram ABSORVIDO; ao encerrar,
// os filhos ainda alarmados voltam a ATIVO.
//
// Dono dos alarmes de nível 2 a 4 e do estado "absorvido" visto pela regra B.  Os alarmes
// de nível 1 pertencem à regra A: a B só envia comandos (CmdA) para absorvê-los/liberá-los.
// Classe de thread única (T_B).
#include <atomic>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "tipos.hpp"
#include "topologia.hpp"

namespace m5a {

class RegraB {
public:
    RegraB(const m5b::Topologia& topo, const ParamsRegras& p, SaidaB& saida,
           std::atomic<uint32_t>& proxIdAlarme);

    void evento(const EvNo& e);      // evento de nível 1 vindo de Q2 (só atualiza contadores)
    void ciclo(int64_t agoraUs);     // passada T -> F -> S

    // nivel: 2 = trafo, 3 = alimentador, 4 = subestação.  0 = sem alarme, 1 = ativo, 2 = absorvido.
    int estado(int nivel, int codigo, int no) const;
    int abertos() const { return static_cast<int>(emUso_.size()); }
    int64_t maxLatenciaUs() const { return maxLatUs_.load(std::memory_order_relaxed); }
    uint64_t ativacoes(int nivel) const { return ativacoes_[nivel - 2]; }

private:
    struct No {
        uint32_t id = 0;
        uint16_t cont = 0;       // filhos com alarme (ativo ou absorvido)
        uint16_t contEmit = 0;   // cont na última emissão
        uint8_t estado = 0;      // 0 nenhum, 1 ativo, 2 absorvido
        uint8_t sujo = 0;
        int64_t tEmitMs = 0;
        int64_t tTrigUs = 0;     // chegada do pacote que levou o contador ao valor atual
    };
    struct FilhoQ { uint32_t id; uint8_t estado; };

    static uint32_t chave(int cod, int no, int nNos) { return static_cast<uint32_t>(cod * nNos + no); }
    No& no(int L, int cod, int node) { return nos_[L][chave(cod, node, nNos_[L])]; }
    const No* acharNo(int L, int cod, int node) const;
    void marcarSujo(int L, int cod, int node);
    void filhos(int L, int node, std::vector<uint32_t>& out) const;   // ids de nós filhos existentes
    int paiDe(int L, int node) const;
    int nf(int L, int node) const { return nf_[L][node]; }
    int limAtiv(int Nf) const;
    int limEnc(int Nf) const;

    void avaliar(int L, int cod, int node, int64_t agoraUs);
    void ativar(int L, int cod, int node, int64_t agoraUs);
    void encerrar(int L, int cod, int node, int64_t agoraUs);
    // marca como ABSORVIDO os filhos ainda ATIVO; devolve os ids de todos os filhos com alarme
    void absorverFilhos(int L, int cod, int node, std::vector<uint32_t>& idsFilhos, bool& houveNovo);
    void emitir(int L, int cod, int node, const No& n, Emissao e, const std::vector<uint32_t>& ids, int64_t agoraUs);
    void registrarLatencia(int64_t trigUs, int64_t agoraUs);

    const m5b::Topologia& topo_;
    ParamsRegras p_;
    SaidaB& saida_;
    std::atomic<uint32_t>& proxId_;

    int nNos_[3];                                   // nós por nível: trafo, alimentador, subestação
    std::vector<uint8_t> nf_[3];                    // filhos existentes por nó
    std::unordered_map<uint32_t, No> nos_[3];       // (código, nó) -> estado
    std::unordered_map<uint32_t, FilhoQ> q1_;       // (código, quarteirão) -> alarme de nível 1
    std::vector<uint32_t> sujos_[3];                // chaves a reavaliar
    std::vector<uint64_t> emUso_;                   // (L << 32 | chave) dos alarmes B abertos
    std::vector<uint32_t> tmp_;
    uint64_t ativacoes_[3] = {0, 0, 0};
    std::atomic<int64_t> maxLatUs_{0};
};

}  // namespace m5a

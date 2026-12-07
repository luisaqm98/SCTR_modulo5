#pragma once
// Lógica de eventos do 5b, sem threads nem sockets (portanto testável).
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "topologia.hpp"

namespace m5b {

using ListaUCs = std::vector<uint32_t>;   // ids em ordem crescente

// ---- Resolução de área -> UCs afetadas ------------------------------------
// UCs com distância <= raio do ponto (x, y), em metros (RG-03). Exato.
ListaUCs ucsNoCirculo(const Topologia& t, double x, double y, double raio);
// UCs de todos os quarteirões da lista (ids de quarteirão em ordem crescente).
ListaUCs ucsNosQuarteiroes(const Topologia& t, const std::vector<uint16_t>& quarteiroes);
// Mantém cada UC com probabilidade p (sorteio independente por UC).
ListaUCs amostrarUCs(const ListaUCs& ucs, double p, std::mt19937& rng);

// ---- Evento ativo e estado por UC ------------------------------------------
struct EventoAtivo {
    uint32_t id = 0;
    uint8_t codigo = 0;
    int64_t tCriacaoMs = 0;
    std::string descricao;
    std::shared_ptr<const ListaUCs> ucs;
    std::vector<uint64_t> bits;   // pertinência O(1): bit u = UC u está no evento

    bool contem(uint32_t uc) const { return (bits[uc >> 6] >> (uc & 63)) & 1ULL; }
};

EventoAtivo montarEvento(uint32_t id, uint8_t codigo, int64_t tMs, std::string descricao,
                         ListaUCs ucs, uint32_t nUCsTotal);

// Código vigente de cada UC.  Em sobreposição vale o evento MAIS RECENTE; ao
// apagá-lo a UC volta ao evento ativo mais recente que a cubra, ou a 0 (RG-04).
// Acesso de uma única thread.
class EstadoEventos {
public:
    explicit EstadoEventos(uint32_t nUCs) : codigo_(nUCs, 0), dono_(nUCs, 0) {}
    void aplicar(EventoAtivo ev);
    bool remover(uint32_t id);
    uint8_t codigo(uint32_t uc) const { return codigo_[uc]; }
    size_t numEventos() const { return eventos_.size(); }

private:
    std::vector<uint8_t> codigo_;
    std::vector<uint32_t> dono_;          // id do evento que "manda" na UC (0 = nenhum)
    std::vector<EventoAtivo> eventos_;    // em ordem de criação (id crescente)
};

// ---- Pacote imediato disperso (RG-05) ------------------------------------
// Cada UC da lista ganha um atraso uniforme em [0, dispMs] ms.  A lista fica
// ordenada por atraso (counting sort) para o emissor só varrer buckets.
struct JobImediato {
    ListaUCs ucs;                 // UCs ordenadas por atraso
    std::vector<uint32_t> desl;   // desl[k]..desl[k+1] = UCs com atraso k ms (dispMs+2 entradas)
    int64_t t0Ms = 0;             // preenchido pelo emissor ao ativar o job
    int proximo = 0;              // próximo bucket a emitir
    int dispMs = 0;
};
JobImediato montarJobImediato(const ListaUCs& ucs, int dispMs, uint32_t semente);

// ---- Roda de pacotes periódicos (RG-02) ------------------------------------
// Fase uniforme em [0, periodoMs) por UC; roda[slot] = UCs que enviam nesse ms.
class RodaPeriodica {
public:
    RodaPeriodica(uint32_t nUCs, int periodoMs, uint32_t semente);
    int periodoMs() const { return periodoMs_; }
    const uint32_t* inicio(int slot) const { return lista_.data() + off_[slot]; }
    const uint32_t* fim(int slot) const { return lista_.data() + off_[slot + 1]; }
    int fase(uint32_t uc) const { return fase_[uc]; }

private:
    int periodoMs_;
    std::vector<int32_t> fase_;
    std::vector<uint32_t> off_, lista_;
};

}  // namespace m5b

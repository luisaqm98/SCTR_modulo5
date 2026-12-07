#pragma once
// Tipos compartilhados do 5a (CEP).  Todos triviais (cópia por memcpy) para
// trafegarem em filas SPSC pré-alocadas, sem alocação dinâmica.
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace m5a {

constexpr int kMaxCodigos = 256;                 // códigos de evento 0..255
constexpr int kMaxUCsPorQuart = 150;             // limite aceito no cadastro (a especificação usa 100)
constexpr int kMaxIds = kMaxUCsPorQuart;         // ids por mensagem de nível 1
constexpr int kMaxAlarmesA = 65535;              // alarmes de nível 1 simultâneos (slot cabe em uint16)

// Capacidades das filas (RP-03)
constexpr size_t kCapQ1 = 65536;    // T_RX -> T_A    (telemetria)
constexpr size_t kCapQ2 = 65536;    // T_A  -> T_B    (eventos de alarme de nível 1)
constexpr size_t kCapQ3 = 16384;    // Q3a: T_A -> T_TX ; Q3b: T_B -> T_TX
constexpr size_t kCapQ4 = 65536;    // T_B  -> T_A    (absorver / liberar)

// Elemento de Q1: um pacote já validado.
struct PacoteTel {
    int64_t chegadaUs;   // steady_clock do 5a, em µs desde a partida
    uint32_t uc;
    uint8_t codigo;
};

enum class Emissao : uint8_t { Ativo = 0, Atualizado = 1, Encerrado = 2 };

// Mensagem de alarme (regra A: nível 1; regra B: níveis 2 a 4).
// Em nível 1, ids = idUC; em níveis 2 a 4, ids = idAlarme dos filhos.
struct MsgAlarme {
    int64_t tsMs;        // relógio do 5a, ms desde a partida
    int64_t tEnfUs;      // instante do enfileiramento (mede RT-05)
    double x, y;         // metros (centroide das UCs afetadas ou centro do nó)
    uint32_t idAlarme;
    uint32_t idNo;       // id do nó no nível correspondente (nomeNo)
    uint16_t nAfet, nTotal, nIds;
    uint8_t regra;       // 'A' ou 'B'
    uint8_t nivel;       // 1 = Q, 2 = T, 3 = F, 4 = S
    uint8_t codigo;
    uint8_t estado;      // Emissao
    uint32_t ids[kMaxIds];
};

// Q2: eventos do ciclo de vida de um alarme de nível 1 (T_A -> T_B).
struct EvNo {
    int64_t chegadaUs;   // pacote que provocou o evento (mede RT-03)
    uint32_t idAlarme;
    uint16_t q;
    uint8_t codigo;
    uint8_t tipo;        // 0 = ativou, 1 = encerrou
};

// Q4: comandos da regra B para a regra A sobre alarmes de nível 1.
struct CmdA {
    uint16_t q;
    uint8_t codigo;
    uint8_t tipo;        // 0 = absorver, 1 = liberar
};

// Parâmetros efetivos das regras (derivados de cep.json).
struct ParamsRegras {
    int64_t tJanMs = 90000;
    int64_t tAvMs = 500;
    int64_t heartbeatMs = 10000;
    int nMin = 3;
    double pAtiv = 0.5, pEnc = 0.2;
    double xAtiv = 0.6, xEnc = 0.4;
    bool atualizarAbsorvidos = false;   // reemite a lista de UCs de alarmes ABSORVIDOS quando mudam
};

// Destinos das mensagens produzidas pelas regras (implementados pelo motor ou pelos testes).
struct SaidaA {
    virtual ~SaidaA() = default;
    virtual void alarme(const MsgAlarme& m) = 0;   // -> Q3a
    virtual void evento(const EvNo& e) = 0;        // -> Q2
};
struct SaidaB {
    virtual ~SaidaB() = default;
    virtual void alarme(const MsgAlarme& m) = 0;   // -> Q3b
    virtual void comando(const CmdA& c) = 0;       // -> Q4
};

}  // namespace m5a

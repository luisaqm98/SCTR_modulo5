#pragma once
// Motor do 5a (CEP): threads T_RX, T_A, T_B, T_TX e T_MON e a máquina de estados (T01..T08).
//
//   5b --UDP:6001--> T_RX --Q1--> T_A (regra A) --Q3a--> T_TX --UDP--> Módulo 3
//                                   |  ^                    ^
//                                  Q2 Q4                   Q3b
//                                   v  |                    |
//                                  T_B (regra B) -----------+        T_MON: log, watchdog, estados
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "config.hpp"
#include "pacote.hpp"
#include "regra_a.hpp"
#include "regra_b.hpp"
#include "spsc.hpp"
#include "tipos.hpp"
#include "topologia.hpp"

namespace m5a {

enum class EstadoCep { Inicializacao, Operacao, Degradado, Erro, Encerrado };
const char* nomeEstadoCep(EstadoCep e);

struct EstatCep {
    uint64_t recebidos = 0, validos = 0, invalidos[kNumErrosPacote] = {};
    uint64_t perdasSeq = 0, foraOrdem = 0, reinicios = 0;
    uint64_t descQ1 = 0, descQ2 = 0, descQ3a = 0, descQ3b = 0, descQ4 = 0;
    uint64_t enviados[5] = {};   // [0] total; [1..4] por nível
    uint64_t errosEnvio = 0, expiradas = 0, alarmesPerdidos = 0;
    double ocupMaxQ1 = 0;        // fração da capacidade
    int64_t latAmaxUs = 0, latBmaxUs = 0, txMaxUs = 0, bExecMaxUs = 0, bJitterMaxUs = 0, rxCustoMaxNs = 0, rxCustoMedNs = 0;
    int abertosA = 0, abertosB = 0;
};

class Cep {
public:
    Cep();
    ~Cep();
    Cep(const Cep&) = delete;
    Cep& operator=(const Cep&) = delete;

    // T01..T03.  caminhoConfig vazio = parâmetros padrão.  Falha => estado ERRO e erro preenchido.
    bool iniciar(const std::string& caminhoConfig, const std::string& caminhoCadastro, std::string& erro);
    // T07 (a partir de OPERACAO/DEGRADADO: esvazia Q3, log final) ou T08 (a partir de ERRO).
    void encerrar();

    EstadoCep estado() const { return estado_.load(); }
    EstatCep estatisticas() const;
    const ConfigCep& config() const { return cfg_; }
    // Ensaio do watchdog: congela a thread ("T_RX", "T_A", "T_B" ou "T_TX") sem atualizar o heartbeat.
    void injetarTravamento(const std::string& thread);
    void liberarTravamento();   // desfaz a pausa (ensaio de Q1 cheia: pausa < 2 s não aciona o watchdog)
    void log(const char* fmt, ...) __attribute__((format(printf, 2, 3)));

private:
    struct SaidaAImpl;
    struct SaidaBImpl;

    void transicao(EstadoCep novo, const char* id, const std::string& motivo);
    int64_t agoraUs() const {
        return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0_).count();
    }
    void loopRx();
    void loopA();
    void loopB();
    void loopTx();
    void loopMon();
    void imprimirEstatisticas();
    void batimento(int idx) { hb_[idx].store(agoraUs() / 1000, std::memory_order_relaxed); }
    bool travado(int idx) const { return travar_.load(std::memory_order_relaxed) == idx; }

    ConfigCep cfg_;
    m5b::Topologia topo_;
    std::atomic<EstadoCep> estado_{EstadoCep::Inicializacao};
    std::chrono::steady_clock::time_point t0_;
    std::mutex mtxLog_;

    int fdRx_ = -1, fdTx_ = -1;
    std::unique_ptr<FilaSpsc<PacoteTel>> q1_;
    std::unique_ptr<FilaSpsc<EvNo>> q2_;
    std::unique_ptr<FilaSpsc<MsgAlarme>> q3a_, q3b_;
    std::unique_ptr<FilaSpsc<CmdA>> q4_;
    std::unique_ptr<SaidaAImpl> saidaA_;
    std::unique_ptr<SaidaBImpl> saidaB_;
    std::unique_ptr<RegraA> regraA_;
    std::unique_ptr<RegraB> regraB_;
    std::atomic<uint32_t> proxId_{1};

    std::thread tRx_, tA_, tB_, tTx_, tMon_;
    std::atomic<bool> pararRx_{false}, pararA_{false}, pararB_{false}, pararTx_{false}, pararMon_{false};
    std::atomic<int64_t> hb_[4];          // T_RX, T_A, T_B, T_TX (ms)
    std::atomic<int> travar_{-1};

    // contadores (escritos por uma thread, lidos pelo monitor)
    std::atomic<uint64_t> recebidos_{0}, validos_{0}, perdasSeq_{0}, foraOrdem_{0}, reinicios_{0};
    std::atomic<uint64_t> inv_[kNumErrosPacote];
    std::atomic<uint64_t> descQ1_{0}, descQ2_{0}, descQ3a_{0}, descQ3b_{0}, descQ4_{0};
    std::atomic<uint64_t> enviados_[5];
    std::atomic<uint64_t> errosEnvio_{0};
    std::atomic<int64_t> txMaxUs_{0}, bExecMaxUs_{0}, bJitterMaxUs_{0}, rxCustoMaxNs_{0}, rxTempoNs_{0};
    std::atomic<size_t> ocupMaxQ1_{0};
};

}  // namespace m5a

#pragma once
// Motor do 5b: thread T_GER que emite a telemetria por UDP (RG-02, RG-05, RT-07).
//
// Estados (Seção 5.1 do TR-05):  INICIALIZACAO -> EMISSAO -> ENCERRADO, e ERRO.
//
// Concorrência: criar/apagar eventos podem ser chamados de qualquer thread
// (GUI, CLI).  Elas preparam tudo fora do laço de envio e entregam um Comando
// por uma fila; só a T_GER altera o estado das UCs.  Não há mutex no laço de
// envio, apenas um flag atômico que avisa que há comando pendente.
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "eventos.hpp"
#include "topologia.hpp"

namespace m5b {

enum class EstadoGerador { Inicializacao, Emissao, Encerrado, Erro };
const char* nomeEstado(EstadoGerador e);

struct ConfigGerador {
    std::string destinoIp = "127.0.0.1";
    uint16_t destinoPorta = 6001;      // porta de recepção do 5a (portaRx)
    int periodoS = 60;                 // Tper
    int dispersaoS = 10;               // Tdisp
    double pRuido = 1e-4;              // probabilidade de ruído por pacote periódico
    uint32_t semente = 42;
    std::string dirSaida = ".";        // onde gravar a verdade-terreno
    int maxEventos = 64;
};

struct InfoEvento {
    uint32_t id = 0;
    uint8_t codigo = 0;
    uint32_t nUCs = 0;
    int64_t tCriacaoMs = 0;
    std::string descricao;
};

struct EstatGerador {
    uint64_t pacotes = 0, periodicos = 0, imediatos = 0, ruido = 0, errosEnvio = 0;
    double taxaPktS = 0;        // média desde a última consulta (>= 0,25 s)
    double atrasoMaxMs = 0;     // maior atraso entre o instante agendado e o envio
    double fracAtrasoAcima10ms = 0;
    int eventosAtivos = 0;
};

struct UdpSock;
struct Lote;

class Gerador {
public:
    Gerador(const Topologia& topo, ConfigGerador cfg);
    ~Gerador();
    Gerador(const Gerador&) = delete;
    Gerador& operator=(const Gerador&) = delete;

    bool iniciar(std::string& erro);   // INICIALIZACAO -> EMISSAO (ou ERRO)
    void parar();                      // -> ENCERRADO
    EstadoGerador estado() const { return estado_.load(); }
    int64_t agoraMs() const;           // ms desde o início da emissão

    // Devolvem o idEvento (>0) ou 0 e preenchem erro.  p = probabilidade de afetação por UC.
    uint32_t criarEventoCirculo(int codigo, double x, double y, double raio, double p,
                                std::string& erro);
    uint32_t criarEventoQuarteiroes(int codigo, const std::vector<uint16_t>& quarteiroes, double p,
                                    const std::string& descricao, std::string& erro);
    bool apagarEvento(uint32_t id, std::string& erro);

    std::vector<InfoEvento> listar() const;
    uint64_t versaoRegistro() const { return versao_.load(); }
    EstatGerador estatisticas() const;
    const ConfigGerador& config() const { return cfg_; }

private:
    struct Comando {
        bool criar = false;
        uint32_t id = 0;
        EventoAtivo ev;
        JobImediato job;
    };
    struct Reg {
        InfoEvento info;
        std::shared_ptr<const ListaUCs> ucs;
    };

    uint32_t criarComUCs(int codigo, const std::string& desc, ListaUCs ucs, double p,
                         std::string& erro);
    void escreverVerdade(const std::string& linha);
    void loop();                                  // corpo da T_GER
    void drenar(int64_t agoraMs);
    void processarTick(int64_t tick, int64_t agoraMs);
    void emitir(uint32_t uc, uint8_t codigo, int64_t tsMs);
    void enviarLote();

    const Topologia& topo_;
    ConfigGerador cfg_;
    std::atomic<EstadoGerador> estado_{EstadoGerador::Inicializacao};
    std::chrono::steady_clock::time_point t0_;
    std::thread thread_;
    std::atomic<bool> parar_{false};

    // fila de comandos (UI/CLI -> T_GER) e registro de eventos
    mutable std::mutex mtx_;
    std::vector<Comando> fila_;
    std::atomic<bool> cmdPend_{false};
    std::vector<Reg> registro_;
    uint32_t proxId_ = 1;
    int reservados_ = 0;
    std::atomic<uint64_t> versao_{0};

    // arquivos de verdade-terreno
    std::mutex mtxArq_;
    FILE* arqVerdade_ = nullptr;
    FILE* arqRuido_ = nullptr;

    // estado exclusivo da T_GER
    std::unique_ptr<EstadoEventos> estadoEv_;
    std::unique_ptr<RodaPeriodica> roda_;
    std::vector<JobImediato> jobs_;
    std::unique_ptr<UdpSock> sock_;
    std::unique_ptr<Lote> lote_;
    uint64_t seq_ = 0;
    uint32_t rngTel_ = 12345, rngRuido_ = 0;      // geradores simples (xorshift)
    uint64_t locPeriodicos_ = 0, locImediatos_ = 0, locRuido_ = 0;

    // estatísticas (escritas pela T_GER, lidas pela GUI)
    std::atomic<uint64_t> nPacotes_{0}, nPeriodicos_{0}, nImediatos_{0}, nRuido_{0}, nErros_{0},
        nAtrasados_{0};
    std::atomic<int64_t> atrasoMaxUs_{0};
    mutable std::mutex mtxStat_;
    mutable uint64_t prevPac_ = 0;
    mutable std::chrono::steady_clock::time_point prevT_;
    mutable double taxa_ = 0;
};

}  // namespace m5b

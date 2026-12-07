// 5a (CEP) em modo console.
//   modulo5a [--config cep.json] [--cadastro cadastro.csv] [--duracao S] [--travar T_A:S[:DUR]]
// Encerra com Ctrl+C (T07).  Código de saída 1 se terminar em ERRO (T08).
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <thread>

#include "cep.hpp"

namespace {
volatile std::sig_atomic_t g_sinal = 0;
void aoSinal(int) { g_sinal = 1; }
bool existe(const std::string& c) { return std::ifstream(c).good(); }
void uso() {
    std::puts("uso: modulo5a [--config cep.json] [--cadastro cadastro.csv] [--duracao S] [--travar T_A:S[:DUR]]\n"
              "  --config    parâmetros (Apêndice B). Sem a opção usa ./cep.json se existir, senão os padrões.\n"
              "  --cadastro  CSV gerado pelo 5b (padrão: cadastro.csv)\n"
              "  --duracao   encerra sozinho após S segundos (para ensaios)\n"
              "  --travar    ensaio: congela a thread (T_RX|T_A|T_B|T_TX) após S segundos; com :DUR pausa só por DUR s\n"
              "              (pausa < 2 s enche Q1 sem acionar o watchdog; congelamento permanente aciona T06)");
}
}  // namespace

int main(int argc, char** argv) {
    std::string config, cadastro = "cadastro.csv", travar;
    double duracao = 0, travarApos = 0, travarDur = 0;   // travarDur > 0: pausa em vez de travamento
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto prox = [&]() -> std::string { return (i + 1 < argc) ? argv[++i] : ""; };
        if (a == "--config") config = prox();
        else if (a == "--cadastro") cadastro = prox();
        else if (a == "--duracao") duracao = std::atof(prox().c_str());
        else if (a == "--travar") {
            const std::string v = prox();
            const size_t c = v.find(':');
            travar = v.substr(0, c);
            travarApos = c == std::string::npos ? 0 : std::atof(v.c_str() + c + 1);
            const size_t c2 = c == std::string::npos ? c : v.find(':', c + 1);
            if (c2 != std::string::npos) travarDur = std::atof(v.c_str() + c2 + 1);
        } else { uso(); return (a == "--ajuda" || a == "-h") ? 0 : 2; }
    }
    if (config.empty() && existe("cep.json")) config = "cep.json";

    std::signal(SIGINT, aoSinal);
    std::signal(SIGTERM, aoSinal);

    m5a::Cep cep;
    std::string erro;
    if (!cep.iniciar(config, cadastro, erro)) {
        std::printf("ERRO: %s\n", erro.c_str());
        cep.encerrar();   // T08
        return 1;
    }
    const auto t0 = std::chrono::steady_clock::now();
    bool travou = false;
    while (!g_sinal && cep.estado() != m5a::EstadoCep::Erro) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        const double dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (duracao > 0 && dt >= duracao) break;
        if (!travar.empty() && !travou && dt >= travarApos) { cep.injetarTravamento(travar); travou = true; }
        if (travou && travarDur > 0 && dt >= travarApos + travarDur) { cep.liberarTravamento(); travarDur = 0; }
    }
    const bool erroFatal = cep.estado() == m5a::EstadoCep::Erro;
    cep.encerrar();   // T07 (ou T08 se estava em ERRO)
    return erroFatal ? 1 : 0;
}

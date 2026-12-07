// 5b em modo console (RI-04): comandos criar, apagar, listar, sair.
//   modulo5b_cli [--semente N] [--destino IP:PORTA] [--periodo S] [--disp S]
//                [--ruido P] [--cadastro ARQ.csv | --sem-cadastro] [--saida DIR]
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#ifdef __linux__
#include <pthread.h>
#endif

#include "gerador.hpp"
#include "topologia.hpp"

using namespace m5b;

namespace {

void uso() {
    std::puts(
        "uso: modulo5b_cli [--semente N] [--destino IP:PORTA] [--periodo S] [--disp S]\n"
        "                  [--ruido P] [--cadastro ARQ.csv | --sem-cadastro] [--saida DIR]\n"
        "comandos: criar <codigo 1-255> <x_m> <y_m> <raio_m> [prob 0-1] | apagar <id> |\n"
        "          listar | status | ajuda | sair");
}

void cli(Gerador& ger, const Topologia& topo) {   // thread T_CLI
#ifdef __linux__
    pthread_setname_np(pthread_self(), "T_CLI");
#endif
    std::string linha;
    std::printf("pronto. digite 'ajuda'.\n");
    std::fflush(stdout);
    while (std::getline(std::cin, linha)) {
        std::istringstream in(linha);
        std::string cmd;
        in >> cmd;
        if (cmd.empty()) continue;
        std::string erro;
        if (cmd == "sair") break;
        if (cmd == "ajuda") {
            uso();
        } else if (cmd == "criar") {
            int cod = 0;
            double x = 0, y = 0, r = 0, p = 1.0;
            if (!(in >> cod >> x >> y >> r)) {
                std::puts("ERRO: uso: criar <codigo> <x> <y> <raio> [prob]");
            } else {
                in >> p;   // opcional; mantém 1.0 se ausente
                if (in.fail()) p = 1.0;
                const uint32_t id = ger.criarEventoCirculo(cod, x, y, r, p, erro);
                if (id) {
                    const auto lst = ger.listar();
                    uint32_t n = 0;
                    for (const auto& e : lst) if (e.id == id) n = e.nUCs;
                    std::printf("OK evento=%u codigo=%d ucs=%u\n", id, cod, n);
                } else {
                    std::printf("ERRO: %s\n", erro.c_str());
                }
            }
        } else if (cmd == "apagar") {
            unsigned id = 0;
            if (!(in >> id)) std::puts("ERRO: uso: apagar <idEvento>");
            else if (ger.apagarEvento(id, erro)) std::printf("OK evento=%u apagado\n", id);
            else std::printf("ERRO: %s\n", erro.c_str());
        } else if (cmd == "listar") {
            const auto lst = ger.listar();
            if (lst.empty()) std::puts("(nenhum evento ativo)");
            for (const auto& e : lst)
                std::printf("evento=%u codigo=%u ucs=%u criado=%.1fs %s\n", e.id, e.codigo, e.nUCs,
                            e.tCriacaoMs / 1000.0, e.descricao.c_str());
        } else if (cmd == "status") {
            const EstatGerador s = ger.estatisticas();
            std::printf("estado=%s pacotes=%llu (periodicos=%llu imediatos=%llu ruido=%llu) "
                        "taxa=%.0f pkt/s atrasoMax=%.2f ms atraso>10ms=%.4f%% erros=%llu eventos=%d ucs=%u\n",
                        nomeEstado(ger.estado()), (unsigned long long)s.pacotes,
                        (unsigned long long)s.periodicos, (unsigned long long)s.imediatos,
                        (unsigned long long)s.ruido, s.taxaPktS, s.atrasoMaxMs,
                        100.0 * s.fracAtrasoAcima10ms, (unsigned long long)s.errosEnvio,
                        s.eventosAtivos, topo.numUCs());
        } else {
            std::printf("ERRO: comando desconhecido '%s' (digite 'ajuda')\n", cmd.c_str());
        }
        std::fflush(stdout);
    }
}

}  // namespace

int main(int argc, char** argv) {
    ConfigGerador cfg;
    std::string cadastro = "cadastro.csv";
    bool salvar = true;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto prox = [&]() -> const char* { return (i + 1 < argc) ? argv[++i] : ""; };
        if (a == "--semente") cfg.semente = static_cast<uint32_t>(std::strtoul(prox(), nullptr, 10));
        else if (a == "--periodo") cfg.periodoS = std::atoi(prox());
        else if (a == "--disp") cfg.dispersaoS = std::atoi(prox());
        else if (a == "--ruido") cfg.pRuido = std::atof(prox());
        else if (a == "--saida") cfg.dirSaida = prox();
        else if (a == "--cadastro") cadastro = prox();
        else if (a == "--sem-cadastro") salvar = false;
        else if (a == "--destino") {
            const std::string d = prox();
            const size_t c = d.find(':');
            cfg.destinoIp = d.substr(0, c);
            if (c != std::string::npos) cfg.destinoPorta = static_cast<uint16_t>(std::atoi(d.c_str() + c + 1));
        } else { uso(); return a == "--ajuda" || a == "-h" ? 0 : 2; }
    }

    const auto t0 = std::chrono::steady_clock::now();
    const Topologia topo = Topologia::gerar(cfg.semente);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("topologia: %u UCs, hash=%s, gerada em %.0f ms (semente %u)\n", topo.numUCs(),
                Topologia::hashHex(topo.hash()).c_str(), ms, cfg.semente);
    std::printf("nós não vazios: Q=%d T=%d F=%d S=%d\n", topo.nosNaoVazios(Nivel::Quarteirao),
                topo.nosNaoVazios(Nivel::Trafo), topo.nosNaoVazios(Nivel::Alimentador),
                topo.nosNaoVazios(Nivel::Subestacao));
    std::string erro;
    if (salvar) {
        if (!topo.salvarCSV(cadastro, erro)) { std::printf("ERRO: %s\n", erro.c_str()); return 1; }
        std::printf("cadastro gravado em %s\n", cadastro.c_str());
    }
    Gerador ger(topo, cfg);
    if (!ger.iniciar(erro)) { std::printf("ERRO: %s\n", erro.c_str()); return 1; }
    std::printf("emissão iniciada -> %s:%u (período %d s, dispersão %d s)\n", cfg.destinoIp.c_str(),
                cfg.destinoPorta, cfg.periodoS, cfg.dispersaoS);

    std::thread tCli(cli, std::ref(ger), std::cref(topo));
    tCli.join();
    ger.parar();
    const EstatGerador s = ger.estatisticas();
    std::printf("encerrado: %llu pacotes enviados, atraso máx %.2f ms\n", (unsigned long long)s.pacotes, s.atrasoMaxMs);
    return 0;
}

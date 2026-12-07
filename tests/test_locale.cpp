// Regressão: o JSON emitido pelo 5b e pelo 5a não pode depender do locale do processo.
// (O Qt chama setlocale(LC_ALL, ""); em pt_BR o printf escreveria "0,0", e o 5a rejeitaria 100% dos pacotes.)
// Se o locale pt_BR não existir na máquina, o teste usa de_DE e, na falta dos dois, avisa e sai com 0.
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>

#include <clocale>
#include <cstdio>
#include <cstring>
#include <string>

#include "gerador.hpp"
#include "pacote.hpp"
#include "serializar.hpp"
#include "topologia.hpp"

static int falhas = 0, checks = 0;
#define CHECK(c)                                                                  \
    do {                                                                          \
        ++checks;                                                                 \
        if (!(c)) { ++falhas; std::printf("  FALHOU %s:%d: %s\n", __FILE__, __LINE__, #c); } \
    } while (0)

int main() {
    const char* candidatos[] = {"pt_BR.UTF-8", "pt_BR.utf8", "pt_BR", "de_DE.UTF-8", "de_DE.utf8"};
    bool ativo = false;
    for (const char* l : candidatos)
        if (std::setlocale(LC_ALL, l)) { std::printf("locale de teste: %s\n", l); ativo = true; break; }
    if (!ativo) { std::puts("AVISO: nenhum locale com vírgula decimal instalado; teste não executado."); return 0; }
    char t[32];
    std::snprintf(t, sizeof t, "%.1f", 0.0);
    CHECK(std::strchr(t, ',') != nullptr);   // prova que o locale está mesmo ativo (printf escreveria "0,0")

    // 1) telemetria real do Gerador -> socket UDP -> parser do 5a
    const m5b::Topologia topo = m5b::Topologia::gerar(42);
    int sk = ::socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(6199); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(::bind(sk, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0);
    timeval tv{2, 0}; setsockopt(sk, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    m5b::ConfigGerador cfg; cfg.destinoPorta = 6199; cfg.periodoS = 1; cfg.pRuido = 0; cfg.dirSaida = "/tmp";
    {
        m5b::Gerador g(topo, cfg); std::string erro;
        CHECK(g.iniciar(erro));
        int ok = 0, ruins = 0;
        for (int i = 0; i < 200; ++i) {
            char buf[512]; const ssize_t n = ::recv(sk, buf, sizeof buf, 0);
            if (n <= 0) break;
            m5a::Telemetria p;
            if (m5a::parseTelemetria(buf, static_cast<size_t>(n), topo.numUCs(), p) == m5a::ErroPacote::Ok) ++ok;
            else { ++ruins; if (ruins == 1) std::printf("  pacote rejeitado: %.*s\n", (int)n, buf); }
        }
        g.parar();
        CHECK(ok >= 100 && ruins == 0);
        std::printf("  telemetria: %d válidos, %d rejeitados\n", ok, ruins);
    }
    ::close(sk);

    // 2) alarme do 5a: x e y com ponto
    m5a::MsgAlarme m{}; m.idAlarme = 1; m.regra = 'A'; m.nivel = 1; m.estado = 0; m.codigo = 1;
    m.x = 8123.4; m.y = 6021.7; m.nIds = 0; m.nAfet = 3; m.nTotal = 4;
    char saida[1024]; const size_t n = m5a::serializarAlarme(m, 1, saida, sizeof saida);
    CHECK(n > 0);
    const std::string js(saida, n);
    CHECK(js.find("\"x\":8123.4") != std::string::npos && js.find("\"y\":6021.7") != std::string::npos);
    CHECK(js.find(',', js.find("\"x\":")) > js.find("8123.4"));   // nenhuma vírgula dentro do número
    std::printf("\n%d verificações, %d falha(s)\n", checks, falhas);
    return falhas ? 1 : 0;
}

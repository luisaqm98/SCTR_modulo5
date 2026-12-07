#pragma once
// Parâmetros do 5a (Apêndice B do documento) lidos de cep.json (RC-09).
#include <string>

#include "tipos.hpp"

namespace m5a {

struct ConfigCep {
    int tJanS = 90;          // janela da regra A (s), >= 90 (>= 1,5 Tper)
    int tAvMs = 500;         // período de T_A (expiração/ATUALIZADO) e de T_B (ms)
    int nMin = 3;            // mínimo de UCs para alarme de quarteirão
    double pAtiv = 0.5;      // ativação da regra A (fração do quarteirão)
    double pEnc = 0.2;       // encerramento da regra A
    double xAtiv = 0.6;      // ativação da regra B (fração dos filhos)
    double xEnc = 0.4;       // encerramento da regra B
    int heartbeatS = 10;     // reenvio dos alarmes ATIVO (s)
    bool atualizarAbsorvidos = false;   // extra: alarmes absorvidos continuam enviando ATUALIZADO (padrão: não, como na especificação)
    int portaRx = 6001;      // porta UDP de recepção da telemetria
    std::string destinoM3 = "127.0.0.1:6003";   // IPv4:porta do Módulo 3

    // preenchidos por validar()
    std::string m3Ip;
    int m3Porta = 0;

    // Valida todos os parâmetros. Em caso de erro devolve false e a mensagem NOMEIA o parâmetro.
    bool validar(std::string& erro);
    // Lê o arquivo (objeto JSON plano); chaves ausentes mantêm o padrão; chave desconhecida é erro.
    static bool carregar(const std::string& caminho, ConfigCep& cfg, std::string& erro);
    // Igual a carregar(), a partir do texto JSON (usado pelos testes).
    static bool carregarTexto(const std::string& json, ConfigCep& cfg, std::string& erro);

    ParamsRegras params() const;
};

}  // namespace m5a

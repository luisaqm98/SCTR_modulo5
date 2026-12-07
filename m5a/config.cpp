#include "config.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>

namespace m5a {
namespace {

struct Valor {
    bool texto = false;
    std::string s;
};

// Objeto JSON plano: { "chave": numero | "texto" | true | false | null, ... }
bool lerObjetoPlano(const std::string& t, std::map<std::string, Valor>& out, std::string& erro) {
    size_t i = 0;
    auto ws = [&] { while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) ++i; };
    auto str = [&](std::string& r) {
        if (i >= t.size() || t[i] != '"') return false;
        ++i;
        r.clear();
        while (i < t.size() && t[i] != '"') {
            if (t[i] == '\\' && i + 1 < t.size()) ++i;
            r += t[i++];
        }
        if (i >= t.size()) return false;
        ++i;
        return true;
    };
    ws();
    if (i >= t.size() || t[i] != '{') { erro = "cep.json: esperado um objeto JSON '{...}'"; return false; }
    ++i;
    ws();
    if (i < t.size() && t[i] == '}') return true;
    for (;;) {
        ws();
        std::string k;
        if (!str(k)) { erro = "cep.json: chave inválida perto da posição " + std::to_string(i); return false; }
        ws();
        if (i >= t.size() || t[i] != ':') { erro = "cep.json: esperado ':' após '" + k + "'"; return false; }
        ++i;
        ws();
        Valor v;
        if (i < t.size() && t[i] == '"') {
            v.texto = true;
            if (!str(v.s)) { erro = "cep.json: texto sem fim em '" + k + "'"; return false; }
        } else {
            const size_t ini = i;
            while (i < t.size() && t[i] != ',' && t[i] != '}' && !std::isspace(static_cast<unsigned char>(t[i]))) ++i;
            v.s = t.substr(ini, i - ini);
            if (v.s.empty()) { erro = "cep.json: valor ausente em '" + k + "'"; return false; }
        }
        out[k] = v;
        ws();
        if (i < t.size() && t[i] == ',') { ++i; continue; }
        if (i < t.size() && t[i] == '}') { ++i; break; }
        erro = "cep.json: esperado ',' ou '}' após '" + k + "'";
        return false;
    }
    ws();
    if (i != t.size()) { erro = "cep.json: conteúdo após o objeto"; return false; }
    return true;
}

bool numero(const std::map<std::string, Valor>& m, const char* chave, double& v, std::string& erro) {
    auto it = m.find(chave);
    if (it == m.end()) return true;   // mantém o padrão
    if (it->second.texto) { erro = std::string("parâmetro '") + chave + "' deve ser numérico"; return false; }
    char* fim = nullptr;
    v = std::strtod(it->second.s.c_str(), &fim);
    if (fim == it->second.s.c_str() || *fim != '\0' || !std::isfinite(v)) {
        erro = std::string("parâmetro '") + chave + "' não é um número: " + it->second.s;
        return false;
    }
    return true;
}

bool inteiro(const std::map<std::string, Valor>& m, const char* chave, int& v, std::string& erro) {
    double d = v;
    if (!numero(m, chave, d, erro)) return false;
    if (std::floor(d) != d || std::abs(d) > 2e9) {
        erro = std::string("parâmetro '") + chave + "' deve ser inteiro";
        return false;
    }
    v = static_cast<int>(d);
    return true;
}

bool booleano(const std::map<std::string, Valor>& m, const char* chave, bool& v, std::string& erro) {
    auto it = m.find(chave);
    if (it == m.end()) return true;
    if (!it->second.texto && (it->second.s == "true" || it->second.s == "1")) { v = true; return true; }
    if (!it->second.texto && (it->second.s == "false" || it->second.s == "0")) { v = false; return true; }
    erro = std::string("parâmetro '") + chave + "' deve ser true ou false";
    return false;
}

std::string fmt(double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

bool faixaInt(const char* nome, int v, int lo, int hi, std::string& erro) {
    if (v >= lo && v <= hi) return true;
    erro = std::string("parâmetro '") + nome + "' fora da faixa [" + std::to_string(lo) + "; " +
           std::to_string(hi) + "]: valor " + std::to_string(v);
    return false;
}

}  // namespace

bool ConfigCep::carregarTexto(const std::string& json, ConfigCep& cfg, std::string& erro) {
    std::map<std::string, Valor> m;
    if (!lerObjetoPlano(json, m, erro)) return false;
    static const char* conhecidas[] = {"tJanS", "tAvMs", "nMin", "pAtiv", "pEnc", "xAtiv", "xEnc",
                                       "heartbeatS", "portaRx", "destinoM3", "atualizarAbsorvidos"};
    for (const auto& kv : m) {
        bool ok = false;
        for (const char* c : conhecidas) ok = ok || kv.first == c;
        if (!ok) { erro = "cep.json: parâmetro desconhecido '" + kv.first + "'"; return false; }
    }
    ConfigCep c = cfg;
    if (!inteiro(m, "tJanS", c.tJanS, erro) || !inteiro(m, "tAvMs", c.tAvMs, erro) ||
        !inteiro(m, "nMin", c.nMin, erro) || !numero(m, "pAtiv", c.pAtiv, erro) ||
        !numero(m, "pEnc", c.pEnc, erro) || !numero(m, "xAtiv", c.xAtiv, erro) ||
        !numero(m, "xEnc", c.xEnc, erro) || !inteiro(m, "heartbeatS", c.heartbeatS, erro) ||
        !inteiro(m, "portaRx", c.portaRx, erro) || !booleano(m, "atualizarAbsorvidos", c.atualizarAbsorvidos, erro))
        return false;
    auto d = m.find("destinoM3");
    if (d != m.end()) {
        if (!d->second.texto) { erro = "parâmetro 'destinoM3' deve ser um texto \"IP:porta\""; return false; }
        c.destinoM3 = d->second.s;
    }
    cfg = c;
    return true;
}

bool ConfigCep::carregar(const std::string& caminho, ConfigCep& cfg, std::string& erro) {
    std::ifstream f(caminho);
    if (!f) { erro = "não foi possível abrir " + caminho; return false; }
    std::stringstream ss;
    ss << f.rdbuf();
    return carregarTexto(ss.str(), cfg, erro);
}

bool ConfigCep::validar(std::string& erro) {
    if (!faixaInt("tJanS", tJanS, 90, 3600, erro)) return false;
    if (!faixaInt("tAvMs", tAvMs, 100, 5000, erro)) return false;
    if (!faixaInt("nMin", nMin, 1, 20, erro)) return false;
    if (!(pAtiv > 0.0 && pAtiv <= 1.0)) { erro = "parâmetro 'pAtiv' fora da faixa (0; 1]: valor " + fmt(pAtiv); return false; }
    if (!(pEnc > 0.0 && pEnc < 1.0)) { erro = "parâmetro 'pEnc' fora da faixa (0; 1): valor " + fmt(pEnc); return false; }
    if (!(pEnc < pAtiv)) { erro = "parâmetros 'pEnc' e 'pAtiv': exige-se 0 < pEnc < pAtiv (pEnc=" + fmt(pEnc) + ", pAtiv=" + fmt(pAtiv) + ")"; return false; }
    if (!(xAtiv > 0.0 && xAtiv <= 1.0)) { erro = "parâmetro 'xAtiv' fora da faixa (0; 1]: valor " + fmt(xAtiv); return false; }
    if (!(xEnc > 0.0 && xEnc < 1.0)) { erro = "parâmetro 'xEnc' fora da faixa (0; 1): valor " + fmt(xEnc); return false; }
    if (!(xEnc < xAtiv)) { erro = "parâmetros 'xEnc' e 'xAtiv': exige-se 0 < xEnc < xAtiv (xEnc=" + fmt(xEnc) + ", xAtiv=" + fmt(xAtiv) + ")"; return false; }
    if (!faixaInt("heartbeatS", heartbeatS, 1, 60, erro)) return false;
    if (!faixaInt("portaRx", portaRx, 1024, 65535, erro)) return false;

    const size_t c = destinoM3.rfind(':');
    int a, b, cc, dd;
    char resto;
    if (c == std::string::npos ||
        std::sscanf(destinoM3.substr(0, c).c_str(), "%d.%d.%d.%d%c", &a, &b, &cc, &dd, &resto) != 4 ||
        a < 0 || a > 255 || b < 0 || b > 255 || cc < 0 || cc > 255 || dd < 0 || dd > 255) {
        erro = "parâmetro 'destinoM3' inválido (esperado IPv4:porta): " + destinoM3;
        return false;
    }
    char* fim = nullptr;
    const long porta = std::strtol(destinoM3.c_str() + c + 1, &fim, 10);
    if (*fim != '\0' || destinoM3.size() == c + 1 || porta < 1 || porta > 65535) {
        erro = "parâmetro 'destinoM3': porta inválida em " + destinoM3;
        return false;
    }
    m3Ip = destinoM3.substr(0, c);
    m3Porta = static_cast<int>(porta);
    return true;
}

ParamsRegras ConfigCep::params() const {
    ParamsRegras p;
    p.tJanMs = static_cast<int64_t>(tJanS) * 1000;
    p.tAvMs = tAvMs;
    p.heartbeatMs = static_cast<int64_t>(heartbeatS) * 1000;
    p.nMin = nMin;
    p.pAtiv = pAtiv;
    p.pEnc = pEnc;
    p.xAtiv = xAtiv;
    p.xEnc = xEnc;
    p.atualizarAbsorvidos = atualizarAbsorvidos;
    return p;
}

}  // namespace m5a

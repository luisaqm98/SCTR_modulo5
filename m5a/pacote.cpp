#include "pacote.hpp"

#include <cstring>

namespace m5a {

const char* nomeErroPacote(ErroPacote e) {
    switch (e) {
        case ErroPacote::Ok: return "ok";
        case ErroPacote::JsonInvalido: return "json_invalido";
        case ErroPacote::CampoAusente: return "campo_ausente";
        case ErroPacote::IdUcDesconhecido: return "idUC_desconhecido";
        case ErroPacote::CodigoForaFaixa: return "codigo_fora_faixa";
        default: return "tipo_invalido";
    }
}

namespace {

struct Leitor {
    const char* p;
    const char* fim;
    void ws() { while (p < fim && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p; }
    bool fim_() const { return p >= fim; }
};

// Lê string "..." sem aceitar caracteres de controle; devolve o conteúdo bruto (sem aspas).
bool lerString(Leitor& l, const char*& ini, size_t& len) {
    if (l.fim_() || *l.p != '"') return false;
    ++l.p;
    ini = l.p;
    while (l.p < l.fim && *l.p != '"') {
        if (static_cast<unsigned char>(*l.p) < 0x20) return false;
        if (*l.p == '\\') {
            ++l.p;
            if (l.fim_()) return false;
        }
        ++l.p;
    }
    if (l.fim_()) return false;
    len = static_cast<size_t>(l.p - ini);
    ++l.p;
    return true;
}

// Pula um valor JSON qualquer (para campos desconhecidos), com profundidade limitada.
bool pularValor(Leitor& l, int prof);

bool pularString(Leitor& l) {
    const char* i;
    size_t n;
    return lerString(l, i, n);
}

bool pularValor(Leitor& l, int prof) {
    if (prof > 8) return false;
    l.ws();
    if (l.fim_()) return false;
    const char c = *l.p;
    if (c == '"') return pularString(l);
    if (c == '{' || c == '[') {
        const char fecha = (c == '{') ? '}' : ']';
        ++l.p;
        l.ws();
        if (!l.fim_() && *l.p == fecha) { ++l.p; return true; }
        for (;;) {
            if (c == '{') {
                l.ws();
                if (!pularString(l)) return false;
                l.ws();
                if (l.fim_() || *l.p != ':') return false;
                ++l.p;
            }
            if (!pularValor(l, prof + 1)) return false;
            l.ws();
            if (l.fim_()) return false;
            if (*l.p == ',') { ++l.p; continue; }
            if (*l.p == fecha) { ++l.p; return true; }
            return false;
        }
    }
    // número ou literal (true/false/null)
    const char* ini = l.p;
    while (l.p < l.fim && *l.p != ',' && *l.p != '}' && *l.p != ']' && *l.p != ' ' && *l.p != '\t' &&
           *l.p != '\n' && *l.p != '\r')
        ++l.p;
    return l.p > ini;
}

// Inteiro não negativo (JSON): dígitos apenas; devolve false se tiver sinal, ponto ou expoente.
bool lerUInt(Leitor& l, uint64_t& v) {
    l.ws();
    const char* ini = l.p;
    uint64_t r = 0;
    while (l.p < l.fim && *l.p >= '0' && *l.p <= '9') {
        if (r > (UINT64_MAX - 9) / 10) return false;
        r = r * 10 + static_cast<uint64_t>(*l.p - '0');
        ++l.p;
    }
    if (l.p == ini) return false;
    if (l.p < l.fim && (*l.p == '.' || *l.p == 'e' || *l.p == 'E')) return false;
    v = r;
    return true;
}

enum Campo { kVersao = 1, kTipo = 2, kIdUc = 4, kSeq = 8, kTs = 16, kCod = 32, kTodos = 63 };

}  // namespace

ErroPacote parseTelemetria(const char* dados, size_t n, uint32_t numUCs, Telemetria& out) {
    Leitor l{dados, dados + n};
    l.ws();
    if (l.fim_() || *l.p != '{') return ErroPacote::JsonInvalido;
    ++l.p;

    int vistos = 0;
    bool tipoOk = false, versaoOk = false;
    uint64_t idUc = 0, seq = 0, ts = 0, cod = 0;
    bool codNegativo = false, codGrande = false;

    l.ws();
    if (!l.fim_() && *l.p == '}') {
        ++l.p;
    } else {
        for (;;) {
            l.ws();
            const char* k;
            size_t kl;
            if (!lerString(l, k, kl)) return ErroPacote::JsonInvalido;
            l.ws();
            if (l.fim_() || *l.p != ':') return ErroPacote::JsonInvalido;
            ++l.p;
            l.ws();

            if (kl == 6 && std::memcmp(k, "versao", 6) == 0) {
                uint64_t v;
                if (!lerUInt(l, v)) return ErroPacote::JsonInvalido;
                versaoOk = (v == 1);
                vistos |= kVersao;
            } else if (kl == 4 && std::memcmp(k, "tipo", 4) == 0) {
                const char* s;
                size_t sl;
                if (!lerString(l, s, sl)) return ErroPacote::JsonInvalido;
                tipoOk = (sl == 10 && std::memcmp(s, "TELEMETRIA", 10) == 0);
                vistos |= kTipo;
            } else if (kl == 4 && std::memcmp(k, "idUC", 4) == 0) {
                if (!lerUInt(l, idUc)) return ErroPacote::JsonInvalido;
                vistos |= kIdUc;
            } else if (kl == 3 && std::memcmp(k, "seq", 3) == 0) {
                if (!lerUInt(l, seq)) return ErroPacote::JsonInvalido;
                vistos |= kSeq;
            } else if (kl == 4 && std::memcmp(k, "tsMs", 4) == 0) {
                if (!lerUInt(l, ts)) return ErroPacote::JsonInvalido;
                vistos |= kTs;
            } else if (kl == 12 && std::memcmp(k, "codigoEvento", 12) == 0) {
                if (!l.fim_() && *l.p == '-') {   // negativo: JSON válido, mas fora da faixa
                    codNegativo = true;
                    if (!pularValor(l, 0)) return ErroPacote::JsonInvalido;
                } else {
                    if (!lerUInt(l, cod)) return ErroPacote::JsonInvalido;
                    codGrande = cod > 255;
                }
                vistos |= kCod;
            } else {
                if (!pularValor(l, 0)) return ErroPacote::JsonInvalido;   // campo desconhecido
            }

            l.ws();
            if (l.fim_()) return ErroPacote::JsonInvalido;
            if (*l.p == ',') { ++l.p; continue; }
            if (*l.p == '}') { ++l.p; break; }
            return ErroPacote::JsonInvalido;
        }
    }
    l.ws();
    if (!l.fim_()) return ErroPacote::JsonInvalido;   // lixo depois do objeto

    if (vistos != kTodos) return ErroPacote::CampoAusente;
    if (!versaoOk || !tipoOk) return ErroPacote::TipoInvalido;
    if (idUc >= numUCs) return ErroPacote::IdUcDesconhecido;
    if (codNegativo || codGrande) return ErroPacote::CodigoForaFaixa;
    out.uc = static_cast<uint32_t>(idUc);
    out.seq = seq;
    out.tsMs = static_cast<int64_t>(ts);
    out.codigo = static_cast<int>(cod);
    return ErroPacote::Ok;
}

}  // namespace m5a

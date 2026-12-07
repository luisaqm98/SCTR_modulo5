#include "serializar.hpp"

#include "numfmt.hpp"

#include <cstdio>

#include "niveis.hpp"

namespace m5a {

size_t serializarAlarme(const MsgAlarme& m, uint64_t seqSaida, char* buf, size_t cap) {
    static const char* kEstado[3] = {"ATIVO", "ATUALIZADO", "ENCERRADO"};
    const m5b::Nivel nv = static_cast<m5b::Nivel>(m.nivel - 1);
    size_t n = 0;
    auto add = [&](const char* fmt, auto... args) {
        if (n >= cap) return;
        const int r = std::snprintf(buf + n, cap - n, fmt, args...);
        if (r < 0 || static_cast<size_t>(r) >= cap - n) n = cap;   // estouro => sinaliza falha
        else n += static_cast<size_t>(r);
    };
    auto lit = [&](const char* t) { add("%s", t); };
    add("{\"versao\":1,\"tipo\":\"ALARME\",\"idAlarme\":%u,\"regra\":\"%c\",\"nivel\":%u,\"idNo\":\"%s\","
        "\"codigoEvento\":%u,\"estado\":\"%s\",\"seq\":%llu,\"tsMs\":%lld",
        m.idAlarme, m.regra, static_cast<unsigned>(m.nivel), m5b::nomeNo(nv, static_cast<int>(m.idNo)).c_str(),
        static_cast<unsigned>(m.codigo), kEstado[m.estado > 2 ? 2 : m.estado],
        static_cast<unsigned long long>(seqSaida), static_cast<long long>(m.tsMs));
    if (m.nivel == 1) add(",\"nAfetadas\":%u,\"nTotal\":%u", static_cast<unsigned>(m.nAfet), static_cast<unsigned>(m.nTotal));
    // x e y com ponto decimal em qualquer locale
    auto addFixo = [&](const char* chave, double v) {
        add("%s", chave);
        if (n >= cap) return;
        const int r = m5::fmtFixo(buf + n, cap - n, v, 1);
        if (r < 0) n = cap; else n += static_cast<size_t>(r);
    };
    addFixo(",\"x\":", m.x);
    addFixo(",\"y\":", m.y);
    if (m.nIds > 0) {   // ENCERRADO não leva lista
        lit(m.nivel == 1 ? ",\"idsUC\":[" : ",\"idsFilhos\":[");
        for (unsigned i = 0; i < m.nIds; ++i) add(i ? ",%u" : "%u", m.ids[i]);
        lit("]");
    }
    lit("}");
    return n >= cap ? 0 : n;
}

}  // namespace m5a

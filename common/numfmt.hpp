#pragma once
// Formatação numérica independente do locale.
// printf/snprintf respeitam LC_NUMERIC: com o idioma em pt_BR (e o Qt chama setlocale(LC_ALL, "") ao
// iniciar), "%.1f" produz "0,0", e isso NÃO é JSON válido. std::to_chars sempre usa o ponto.
#include <charconv>
#include <cstddef>
#include <system_error>

namespace m5 {

// Escreve v em ponto fixo com 'dec' casas, em buf[0..cap). Devolve o tamanho ou -1 se não coube.
inline int fmtFixo(char* buf, size_t cap, double v, int dec) {
    const auto r = std::to_chars(buf, buf + cap, v, std::chars_format::fixed, dec);
    return r.ec == std::errc() ? static_cast<int>(r.ptr - buf) : -1;
}

}  // namespace m5

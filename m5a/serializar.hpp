#pragma once
// JSON dos alarmes enviados ao Módulo 3 (RI-02): um objeto por datagrama UDP, <= 1.472 bytes.
#include <cstddef>
#include <cstdint>

#include "tipos.hpp"

namespace m5a {

constexpr size_t kMaxDatagrama = 1472;

// Escreve a mensagem em buf (capacidade >= kMaxDatagrama) e devolve o tamanho, ou 0 se não couber.
size_t serializarAlarme(const MsgAlarme& m, uint64_t seqSaida, char* buf, size_t cap);

}  // namespace m5a

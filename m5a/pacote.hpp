#pragma once
// Parser dedicado da telemetria do 5b (RI-01).  Sem alocação, sem biblioteca JSON:
// o custo por pacote é o orçamento de T_RX (RC-02, PA-03 do documento).
#include <cstddef>
#include <cstdint>

namespace m5a {

enum class ErroPacote : uint8_t {
    Ok = 0,
    JsonInvalido,       // não é um objeto JSON bem formado, ou campo com tipo errado
    CampoAusente,       // falta versao, tipo, idUC, seq, tsMs ou codigoEvento
    IdUcDesconhecido,   // idUC >= número de UCs do cadastro
    CodigoForaFaixa,    // codigoEvento fora de 0..255
    TipoInvalido,       // versao != 1 ou tipo != "TELEMETRIA"
};
constexpr int kNumErrosPacote = 6;
const char* nomeErroPacote(ErroPacote e);

struct Telemetria {
    uint32_t uc = 0;
    uint64_t seq = 0;
    int64_t tsMs = 0;
    int codigo = 0;
};

// Campos extras (inclusive aninhados) são ignorados; a ordem dos campos é livre.
ErroPacote parseTelemetria(const char* dados, size_t n, uint32_t numUCs, Telemetria& saida);

}  // namespace m5a

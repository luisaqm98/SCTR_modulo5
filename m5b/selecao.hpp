#pragma once
// Seleção de quarteirões, independente de Qt.
//
// A seleção é SEMPRE guardada na grade base (200x150 bits).  Um ladrilho de
// qualquer nível é apenas uma janela retangular dessa grade; por isso dá para
// misturar níveis (um alimentador inteiro + 3 quarteirões soltos) e trocar o
// nível de visualização sem perder nada.
#include <cstdint>
#include <vector>

#include "niveis.hpp"

namespace m5b {

enum class EstadoLadrilho : uint8_t { Vazio = 0, Parcial = 1, Total = 2 };

class Selecao {
public:
    Selecao() : bits_(kNumQuart, 0), n_(0) {}

    void limpar();
    int numQuarteiroes() const { return n_; }

    bool base(int qc, int qr) const { return bits_[idQuart(qc, qr)] != 0; }
    void definirBase(int qc, int qr, bool v);
    void definirRetBase(const RetBase& r, bool v);

    // Marca/desmarca todos os quarteirões cobertos por UM ladrilho do nível n.
    void definirLadrilho(Nivel n, int tc, int tr, bool v);
    // Idem para o retângulo de ladrilhos [tc0..tc1] x [tr0..tr1] (inclusivo, em
    // qualquer ordem; valores fora da grade são limitados à borda).
    void definirRetLadrilhos(Nivel n, int tc0, int tr0, int tc1, int tr1, bool v);
    // Quarteirões cujo CENTRO está a até raioM do ponto (xm, ym) (metros).
    void definirCirculo(double xm, double ym, double raioM, bool v);

    EstadoLadrilho estado(Nivel n, int tc, int tr) const;

    // Ids dos quarteirões selecionados, em ordem crescente.
    std::vector<uint16_t> quarteiroes() const;

private:
    std::vector<uint8_t> bits_;
    int n_;
};

}  // namespace m5b

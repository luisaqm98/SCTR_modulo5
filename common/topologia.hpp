#pragma once
// Planta sintética gerada pelo 5b (RG-01) e cadastro CSV (RI-03).
//
// Layout em memória (estrutura de arrays):
//  - as UCs são numeradas em ordem de quarteirão; logo as UCs do quarteirão q
//    ocupam o intervalo contíguo [primeiraUC(q), primeiraUC(q+1));
//  - posição em decímetros (inteiros) => o CSV (1 casa decimal em metros) e o
//    hash são exatamente reprodutíveis.
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "niveis.hpp"

namespace m5b {

class Topologia {
public:
    // Gera a planta de forma determinística a partir da semente.
    static Topologia gerar(uint32_t semente);
    // Lê um CSV (idUC,x,y,quarteirao,trafo,alimentador,subestacao) gerado pelo 5b
    // e valida a consistência (ordem, ladrilhos). Devolve false e preenche erro.
    static bool carregarCSV(const std::string& caminho, Topologia& saida, std::string& erro);
    bool salvarCSV(const std::string& caminho, std::string& erro) const;

    uint32_t semente() const { return semente_; }
    uint32_t numUCs() const { return static_cast<uint32_t>(xd_.size()); }

    // UCs de um quarteirão: ids em [primeiraUC(q), primeiraUC(q+1)).
    uint32_t primeiraUC(int q) const { return qInicio_[q]; }
    int ucsNoQuarteirao(int q) const { return static_cast<int>(qInicio_[q + 1] - qInicio_[q]); }

    double x(uint32_t uc) const { return xd_[uc] / 10.0; }   // metros
    double y(uint32_t uc) const { return yd_[uc] / 10.0; }
    int quarteiraoDe(uint32_t uc) const { return qDe_[uc]; }
    int noDe(Nivel n, uint32_t uc) const { return ladrilhoDeQuart(n, qDe_[uc]); }

    // Número de UCs em um ladrilho (0 => nó vazio, que não existe no cadastro).
    int contagem(Nivel n, int tc, int tr) const {
        return contagem_[static_cast<int>(n)][idLadrilho(n, tc, tr)];
    }
    int contagemId(Nivel n, int id) const { return contagem_[static_cast<int>(n)][id]; }
    int maxContagem(Nivel n) const { return maxContagem_[static_cast<int>(n)]; }
    int nosNaoVazios(Nivel n) const;

    // Hash FNV-1a 64 bits do conteúdo (contagens + posições).
    uint64_t hash() const { return hash_; }
    static std::string hashHex(uint64_t h);

    // Parâmetro central da densidade usado na calibração (informativo).
    double lambdaCentral() const { return lambdaCentral_; }

private:
    void finalizar();   // calcula contagens por nível e hash

    uint32_t semente_ = 0;
    double lambdaCentral_ = 0;
    std::vector<uint32_t> qInicio_;   // kNumQuart + 1
    std::vector<int32_t> xd_, yd_;    // decímetros
    std::vector<uint16_t> qDe_;       // quarteirão de cada UC
    std::array<std::vector<int>, kNumNiveis> contagem_;
    std::array<int, kNumNiveis> maxContagem_{};
    uint64_t hash_ = 0;
};

}  // namespace m5b

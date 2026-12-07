#pragma once
// Fila circular SPSC (um produtor, um consumidor), sem bloqueio, limitada e
// pré-alocada (RP-03).  push() nunca bloqueia: fila cheia => devolve false e o
// chamador descarta e conta.
#include <atomic>
#include <cstddef>
#include <memory>
#include <type_traits>

namespace m5a {

template <typename T>
class FilaSpsc {
    static_assert(std::is_trivially_copyable<T>::value, "elemento deve ser trivialmente copiável");

public:
    explicit FilaSpsc(size_t capacidadePotenciaDe2)
        : cap_(capacidadePotenciaDe2), mask_(capacidadePotenciaDe2 - 1), dados_(new T[capacidadePotenciaDe2]) {}

    size_t capacidade() const { return cap_; }

    bool push(const T& v) {   // só o produtor
        const size_t t = cauda_.load(std::memory_order_relaxed);
        if (t - cabeca_.load(std::memory_order_acquire) >= cap_) return false;
        dados_[t & mask_] = v;
        cauda_.store(t + 1, std::memory_order_release);
        return true;
    }
    bool pop(T& v) {   // só o consumidor
        const size_t h = cabeca_.load(std::memory_order_relaxed);
        if (h == cauda_.load(std::memory_order_acquire)) return false;
        v = dados_[h & mask_];
        cabeca_.store(h + 1, std::memory_order_release);
        return true;
    }
    // Ocupação aproximada (segura de qualquer thread, usada pelo monitor).
    size_t tamanho() const {
        const size_t c = cauda_.load(std::memory_order_acquire);
        const size_t h = cabeca_.load(std::memory_order_acquire);
        return c >= h ? c - h : 0;
    }

private:
    const size_t cap_, mask_;
    std::unique_ptr<T[]> dados_;
    alignas(64) std::atomic<size_t> cabeca_{0};
    alignas(64) std::atomic<size_t> cauda_{0};
};

}  // namespace m5a

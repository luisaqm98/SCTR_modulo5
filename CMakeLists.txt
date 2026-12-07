cmake_minimum_required(VERSION 3.16)
project(app_algoritmo LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)   # os laços de envio/recepção precisam de otimização
endif()

# -DBUILD_GUI=OFF compila o 5a, o 5b em console e os testes, sem exigir Qt
option(BUILD_GUI "Compilar a interface Qt do 5b (requer Qt6)" ON)

find_package(Threads REQUIRED)

# Opções de aviso só para gcc/clang
function(m5_avisos alvo)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${alvo} PRIVATE -Wall -Wextra)
    endif()
endfunction()

# ---- common: geometria da cidade e cadastro (usado pelos dois módulos) ----------------
add_library(m5_common STATIC common/topologia.cpp)
target_include_directories(m5_common PUBLIC common)
m5_avisos(m5_common)

# ---- 5b: gerador de pacotes (sem Qt) -------------------------------------------------
add_library(m5b_core STATIC m5b/selecao.cpp m5b/eventos.cpp m5b/gerador.cpp)
target_include_directories(m5b_core PUBLIC m5b)
target_link_libraries(m5b_core PUBLIC m5_common Threads::Threads)
m5_avisos(m5b_core)

add_executable(modulo5b_cli m5b/modulo5b_cli.cpp)
target_link_libraries(modulo5b_cli PRIVATE m5b_core)

# ---- 5a: reconhecimento de padrões (CEP) ---------------------------------------------
add_library(m5a_core STATIC
    m5a/pacote.cpp m5a/config.cpp m5a/serializar.cpp
    m5a/regra_a.cpp m5a/regra_b.cpp m5a/cep.cpp)
target_include_directories(m5a_core PUBLIC m5a)
target_link_libraries(m5a_core PUBLIC m5_common Threads::Threads)
m5_avisos(m5a_core)

add_executable(modulo5a m5a/modulo5a_main.cpp)
target_link_libraries(modulo5a PRIVATE m5a_core)

# ---- Testes (ctest) -------------------------------------------------------------------
enable_testing()
add_executable(test_m5b tests/test_m5b.cpp)
target_link_libraries(test_m5b PRIVATE m5b_core)
add_test(NAME test_m5b COMMAND test_m5b)

add_executable(test_m5a tests/test_m5a.cpp)
target_link_libraries(test_m5a PRIVATE m5a_core m5b_core)
add_test(NAME test_m5a COMMAND test_m5a)

add_executable(test_locale tests/test_locale.cpp)
target_link_libraries(test_locale PRIVATE m5a_core m5b_core)
add_test(NAME test_locale COMMAND test_locale)

# ---- Interface Qt do 5b ---------------------------------------------------------------
if(BUILD_GUI)
    set(CMAKE_AUTOMOC ON)
    set(CMAKE_AUTOUIC ON)
    find_package(Qt6 REQUIRED COMPONENTS Core Widgets)

    qt_add_executable(SCTR-modulo5
        m5b/ui/main.cpp
        m5b/ui/interface.cpp
        m5b/ui/interface.hpp
        m5b/ui/interface.ui
        m5b/ui/mapa_widget.cpp
        m5b/ui/mapa_widget.hpp
    )
    target_include_directories(SCTR-modulo5 PRIVATE m5b/ui)
    target_link_libraries(SCTR-modulo5 PRIVATE m5b_core Qt6::Core Qt6::Widgets)
endif()

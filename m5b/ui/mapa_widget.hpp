#pragma once
// Painel de seleção geográfica do 5b.
//
// Por que não um QTableView com um modelo por nível?
//  - O mapa tem UMA extensão fixa (200x150 quarteirões = 20x15 km).  Trafo,
//    alimentador e subestação são ladrilhos de 3, 12 e 48 quarteirões de lado
//    sobre essa mesma grade, e os ladrilhos de borda são MENORES (200 não é
//    múltiplo de 3, 12 ou 48).  Aqui cada ladrilho é desenhado com o tamanho
//    geográfico real (retBase), então nada precisa "se adaptar": só muda o
//    tamanho do ladrilho.
//  - A seleção mora em m5b::Selecao (bits por quarteirão): trocar de nível não
//    perde nada, e níveis podem ser misturados.
//  - Zoom (Ctrl+roda), rolagem, retângulo de arrastar e mapa de calor de
//    densidade saem de graça com QAbstractScrollArea + QPainter.
#include <QAbstractScrollArea>
#include <QString>

#include "niveis.hpp"
#include "selecao.hpp"
#include "topologia.hpp"

class QMouseEvent;
class QPaintEvent;
class QResizeEvent;
class QWheelEvent;

class MapaWidget : public QAbstractScrollArea {
    Q_OBJECT
public:
    explicit MapaWidget(QWidget* parent = nullptr);

    // Os ponteiros pertencem a quem chama e devem sobreviver ao widget.
    void definirDados(const m5b::Topologia* topo, m5b::Selecao* selecao);
    void definirNivel(m5b::Nivel nivel);
    m5b::Nivel nivel() const { return nivel_; }
    void ajustarAJanela();
    void atualizar() { viewport()->update(); }

signals:
    void selecaoAlterada();
    void dicaMapa(const QString& texto);   // texto do ladrilho sob o mouse

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;

private:
    double escalaAjuste() const;
    void atualizarBarras();
    void aplicarZoom(double nova, const QPointF& ancora);
    // Ladrilho sob a posição (coordenadas do viewport). limitar = prender à borda.
    bool ladrilhoEm(const QPointF& pos, bool limitar, int& tc, int& tr) const;
    QString descrever(int tc, int tr) const;

    const m5b::Topologia* topo_ = nullptr;
    m5b::Selecao* sel_ = nullptr;
    m5b::Nivel nivel_ = m5b::Nivel::Quarteirao;
    double escala_ = 4.0;          // pixels por quarteirão
    bool modoAjuste_ = true;       // acompanha o tamanho da janela

    bool arrastando_ = false;
    bool modoAdicionar_ = true;
    int tc0_ = 0, tr0_ = 0, tc1_ = 0, tr1_ = 0;   // retângulo arrastado (em ladrilhos)
    int hoverC_ = -1, hoverR_ = -1;
};

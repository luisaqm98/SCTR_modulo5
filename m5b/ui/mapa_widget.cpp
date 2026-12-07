#include "mapa_widget.hpp"

#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QScrollBar>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

using namespace m5b;

namespace {
// Branco -> azul conforme a densidade (raiz para realçar regiões esparsas).
QColor corDensidade(int n, int maxN) {
    const double t = std::sqrt(static_cast<double>(n) / std::max(1, maxN));
    const auto mistura = [t](int a, int b) { return static_cast<int>(a + t * (b - a)); };
    return QColor(mistura(246, 41), mistura(248, 128), mistura(250, 185));
}
const QColor kSelecao(231, 76, 60);
}  // namespace

MapaWidget::MapaWidget(QWidget* parent) : QAbstractScrollArea(parent) {
    viewport()->setMouseTracking(true);
    viewport()->setCursor(Qt::CrossCursor);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    horizontalScrollBar()->setSingleStep(20);
    verticalScrollBar()->setSingleStep(20);
}

void MapaWidget::definirDados(const Topologia* topo, Selecao* selecao) {
    topo_ = topo;
    sel_ = selecao;
    hoverC_ = hoverR_ = -1;
    arrastando_ = false;
    ajustarAJanela();
}

void MapaWidget::definirNivel(Nivel nivel) {
    nivel_ = nivel;          // a extensão do mapa não muda; só o tamanho do ladrilho
    hoverC_ = hoverR_ = -1;
    arrastando_ = false;
    viewport()->update();
}

double MapaWidget::escalaAjuste() const {
    const QSize v = maximumViewportSize();
    return std::max(0.5, std::min(v.width() / double(kQCols), v.height() / double(kQRows)));
}

void MapaWidget::ajustarAJanela() {
    modoAjuste_ = true;
    escala_ = escalaAjuste();
    atualizarBarras();
    viewport()->update();
}

void MapaWidget::atualizarBarras() {
    const int w = static_cast<int>(kQCols * escala_), h = static_cast<int>(kQRows * escala_);
    horizontalScrollBar()->setRange(0, std::max(0, w - viewport()->width()));
    horizontalScrollBar()->setPageStep(viewport()->width());
    verticalScrollBar()->setRange(0, std::max(0, h - viewport()->height()));
    verticalScrollBar()->setPageStep(viewport()->height());
}

void MapaWidget::resizeEvent(QResizeEvent* e) {
    QAbstractScrollArea::resizeEvent(e);
    if (modoAjuste_) escala_ = escalaAjuste();
    atualizarBarras();
}

void MapaWidget::aplicarZoom(double nova, const QPointF& ancora) {
    const double minimo = std::min(escalaAjuste(), 40.0);
    nova = std::clamp(nova, minimo, 40.0);
    if (std::abs(nova - escala_) < 1e-9) return;
    // mantém sob o cursor o mesmo ponto do mapa
    const double bx = (ancora.x() + horizontalScrollBar()->value()) / escala_;
    const double by = (ancora.y() + verticalScrollBar()->value()) / escala_;
    escala_ = nova;
    modoAjuste_ = (nova <= escalaAjuste() * 1.0001);
    atualizarBarras();
    horizontalScrollBar()->setValue(static_cast<int>(bx * escala_ - ancora.x()));
    verticalScrollBar()->setValue(static_cast<int>(by * escala_ - ancora.y()));
    viewport()->update();
}

void MapaWidget::wheelEvent(QWheelEvent* e) {
    if (e->modifiers() & Qt::ControlModifier) {
        aplicarZoom(escala_ * (e->angleDelta().y() > 0 ? 1.2 : 1.0 / 1.2), e->position());
        e->accept();
    } else {
        QAbstractScrollArea::wheelEvent(e);
    }
}

bool MapaWidget::ladrilhoEm(const QPointF& pos, bool limitar, int& tc, int& tr) const {
    double bx = (pos.x() + horizontalScrollBar()->value()) / escala_;
    double by = (pos.y() + verticalScrollBar()->value()) / escala_;
    if (limitar) {
        bx = std::clamp(bx, 0.0, kQCols - 1e-6);
        by = std::clamp(by, 0.0, kQRows - 1e-6);
    } else if (bx < 0 || by < 0 || bx >= kQCols || by >= kQRows) {
        return false;
    }
    const EspecNivel e = especNivel(nivel_);
    tc = std::min(e.cols - 1, static_cast<int>(bx / e.base));
    tr = std::min(e.rows - 1, static_cast<int>(by / e.base));
    return true;
}

QString MapaWidget::descrever(int tc, int tr) const {
    const RetBase b = retBase(nivel_, tc, tr);
    const int id = idLadrilho(nivel_, tc, tr);
    return QString("%1  |  %2 UCs  |  %3 x %4 quarteirões  |  centro ≈ (%5 m; %6 m)")
        .arg(QString::fromStdString(nomeNo(nivel_, id)))
        .arg(topo_ ? topo_->contagem(nivel_, tc, tr) : 0)
        .arg(b.c1 - b.c0)
        .arg(b.r1 - b.r0)
        .arg(static_cast<int>((b.c0 + b.c1) * 0.5 * kQuartM))
        .arg(static_cast<int>((b.r0 + b.r1) * 0.5 * kQuartM));
}

void MapaWidget::paintEvent(QPaintEvent* ev) {
    QPainter p(viewport());
    p.fillRect(ev->rect(), QColor(236, 240, 243));
    if (!topo_ || !sel_) return;

    const EspecNivel e = especNivel(nivel_);
    const double ox = horizontalScrollBar()->value(), oy = verticalScrollBar()->value();
    const double lado = e.base * escala_;
    const int tc0 = std::max(0, static_cast<int>(ox / lado));
    const int tc1 = std::min(e.cols - 1, static_cast<int>((ox + viewport()->width()) / lado));
    const int tr0 = std::max(0, static_cast<int>(oy / lado));
    const int tr1 = std::min(e.rows - 1, static_cast<int>((oy + viewport()->height()) / lado));
    const int maxN = topo_->maxContagem(nivel_);
    const bool grade = lado >= 5.0;

    auto retPx = [&](const RetBase& b) {
        return QRectF(b.c0 * escala_ - ox, b.r0 * escala_ - oy, (b.c1 - b.c0) * escala_,
                      (b.r1 - b.r0) * escala_);
    };

    for (int tr = tr0; tr <= tr1; ++tr) {
        for (int tc = tc0; tc <= tc1; ++tc) {
            const QRectF r = retPx(retBase(nivel_, tc, tr));
            const int n = topo_->contagem(nivel_, tc, tr);
            p.fillRect(r, n == 0 ? QColor(222, 222, 222) : corDensidade(n, maxN));
            switch (sel_->estado(nivel_, tc, tr)) {
                case EstadoLadrilho::Total:
                    p.fillRect(r, QColor(kSelecao.red(), kSelecao.green(), kSelecao.blue(), 185));
                    break;
                case EstadoLadrilho::Parcial:   // parte dos quarteirões selecionada (outro nível)
                    p.fillRect(r, QBrush(kSelecao, Qt::BDiagPattern));
                    break;
                default:
                    break;
            }
            if (grade) {
                p.setPen(QColor(0, 0, 0, 45));
                p.setBrush(Qt::NoBrush);
                p.drawRect(r);
            }
        }
    }

    if (arrastando_) {   // retângulo em ladrilhos, verde = adiciona, vermelho = remove
        const RetBase a = retBase(nivel_, std::min(tc0_, tc1_), std::min(tr0_, tr1_));
        const RetBase b = retBase(nivel_, std::max(tc0_, tc1_), std::max(tr0_, tr1_));
        const QRectF r = retPx({a.c0, a.r0, b.c1, b.r1});
        const QColor cor = modoAdicionar_ ? QColor(39, 174, 96) : QColor(192, 57, 43);
        p.setPen(QPen(cor, 2, Qt::DashLine));
        p.setBrush(QColor(cor.red(), cor.green(), cor.blue(), 55));
        p.drawRect(r);
    } else if (hoverC_ >= 0) {   // contorno do ladrilho sob o mouse
        p.setPen(QPen(Qt::black, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRect(retPx(retBase(nivel_, hoverC_, hoverR_)));
    }
}

void MapaWidget::mousePressEvent(QMouseEvent* e) {
    if (!sel_ || e->button() != Qt::LeftButton) {
        QAbstractScrollArea::mousePressEvent(e);
        return;
    }
    int tc, tr;
    if (!ladrilhoEm(e->position(), false, tc, tr)) return;
    arrastando_ = true;
    tc0_ = tc1_ = tc;
    tr0_ = tr1_ = tr;
    // começar sobre um ladrilho totalmente marcado => o gesto remove
    modoAdicionar_ = sel_->estado(nivel_, tc, tr) != EstadoLadrilho::Total;
    viewport()->update();
}

void MapaWidget::mouseMoveEvent(QMouseEvent* e) {
    int tc, tr;
    if (arrastando_) {
        if (ladrilhoEm(e->position(), true, tc, tr)) {
            tc1_ = tc;
            tr1_ = tr;
            viewport()->update();
        }
        return;
    }
    if (!topo_) return;
    if (!ladrilhoEm(e->position(), false, tc, tr)) tc = tr = -1;
    if (tc != hoverC_ || tr != hoverR_) {
        hoverC_ = tc;
        hoverR_ = tr;
        const QString txt = tc >= 0 ? descrever(tc, tr) : QString();
        viewport()->setToolTip(txt);
        emit dicaMapa(txt);
        viewport()->update();
    }
}

void MapaWidget::mouseReleaseEvent(QMouseEvent* e) {
    if (!arrastando_ || e->button() != Qt::LeftButton) {
        QAbstractScrollArea::mouseReleaseEvent(e);
        return;
    }
    arrastando_ = false;
    sel_->definirRetLadrilhos(nivel_, tc0_, tr0_, tc1_, tr1_, modoAdicionar_);
    viewport()->update();
    emit selecaoAlterada();
}

#pragma once
#include <QMainWindow>
#include <memory>

#include "gerador.hpp"
#include "selecao.hpp"
#include "topologia.hpp"

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTimer;
QT_END_NAMESPACE

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

private slots:
    void aoMudarNivel(int indice);
    void aoLimparSelecao();
    void aoSelecaoAlterada();
    void aoCriarEvento();
    void aoApagarEvento();
    void aoAlternarEmissao();
    void aoGerarCadastro();
    void aoExportarCadastro();
    void atualizarPeriodico();

private:
    void construirAbaEventos();
    void construirAbaEmissao();
    void recarregarEventos();
    void atualizarBotoesEmissao();
    bool emitindo() const;
    int codigoDoCombo(bool* ok) const;
    void mensagem(const QString& texto, int ms = 6000);

    Ui::MainWindow* ui;
    // ordem importa: o gerador (thread) precisa ser destruído antes da topologia
    m5b::Topologia topo_;
    m5b::Selecao selecao_;
    std::unique_ptr<m5b::Gerador> ger_;
    uint64_t versaoVista_ = ~0ULL;

    QLabel* labelHover_ = nullptr;
    QTimer* timer_ = nullptr;

    // aba "Visualizar/Apagar Eventos"
    QTableWidget* tabelaEventos_ = nullptr;
    QPushButton* btnApagar_ = nullptr;

    // aba "Emissão"
    QLineEdit* editDestino_ = nullptr;
    QSpinBox* spinPorta_ = nullptr;
    QSpinBox* spinPeriodo_ = nullptr;
    QSpinBox* spinDisp_ = nullptr;
    QDoubleSpinBox* spinRuido_ = nullptr;
    QSpinBox* spinSemente_ = nullptr;
    QPushButton* btnGerar_ = nullptr;
    QPushButton* btnEmissao_ = nullptr;
    QPushButton* btnExportar_ = nullptr;
    QLabel* labelEstado_ = nullptr;
    QLabel* labelStats_ = nullptr;
};

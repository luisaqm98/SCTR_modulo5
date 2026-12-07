#include "interface.hpp"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStatusBar>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <initializer_list>

#include "ui_interface.h"

namespace {
constexpr const char* kNomesNivel[m5b::kNumNiveis] = {"Quarteirões", "Trafos", "Alimentadores",
                                                       "Subestações"};
}

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent), ui(new Ui::MainWindow) {
    ui->setupUi(this);

    // Planta sintética (semente 42 por padrão; pode ser regenerada na aba Emissão)
    QApplication::setOverrideCursor(Qt::WaitCursor);
    topo_ = m5b::Topologia::gerar(42);
    QApplication::restoreOverrideCursor();

    // Níveis: o texto vem da própria geometria, então nunca fica fora de sincronia
    for (int n = 0; n < m5b::kNumNiveis; ++n) {
        const m5b::EspecNivel e = m5b::especNivel(static_cast<m5b::Nivel>(n));
        ui->comboNivel->addItem(QString("%1 (%2x%3)").arg(QString::fromUtf8(kNomesNivel[n])).arg(e.cols).arg(e.rows));
    }

    ui->mapa->definirDados(&topo_, &selecao_);
    labelHover_ = new QLabel(this);
    statusBar()->addPermanentWidget(labelHover_);

    construirAbaEventos();
    construirAbaEmissao();

    connect(ui->comboNivel, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            &MainWindow::aoMudarNivel);
    connect(ui->btnAjustar, &QPushButton::clicked, ui->mapa, &MapaWidget::ajustarAJanela);
    connect(ui->btnLimpar, &QPushButton::clicked, this, &MainWindow::aoLimparSelecao);
    connect(ui->btnCriar, &QPushButton::clicked, this, &MainWindow::aoCriarEvento);
    connect(ui->mapa, &MapaWidget::selecaoAlterada, this, &MainWindow::aoSelecaoAlterada);
    connect(ui->mapa, &MapaWidget::dicaMapa, labelHover_, &QLabel::setText);

    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, &MainWindow::atualizarPeriodico);
    timer_->start(400);

    aoSelecaoAlterada();
    atualizarPeriodico();
    mensagem(QString("Cadastro pronto: %1 UCs (hash %2). Inicie a emissão na aba Emissão.")
                 .arg(topo_.numUCs())
                 .arg(QString::fromStdString(m5b::Topologia::hashHex(topo_.hash()))),
             10000);
}

MainWindow::~MainWindow() {
    timer_->stop();
    ger_.reset();   // para a thread T_GER antes de a topologia ser destruída
    delete ui;
}

bool MainWindow::emitindo() const {
    return ger_ && ger_->estado() == m5b::EstadoGerador::Emissao;
}

void MainWindow::mensagem(const QString& texto, int ms) { statusBar()->showMessage(texto, ms); }

// ---------------------------------------------------------------------------
// Aba "Criar Eventos"
// ---------------------------------------------------------------------------
void MainWindow::aoMudarNivel(int indice) {
    ui->mapa->definirNivel(static_cast<m5b::Nivel>(indice));
}

void MainWindow::aoLimparSelecao() {
    selecao_.limpar();
    ui->mapa->atualizar();
    aoSelecaoAlterada();
}

void MainWindow::aoSelecaoAlterada() {
    long ucs = 0;
    for (uint16_t q : selecao_.quarteiroes()) ucs += topo_.ucsNoQuarteirao(q);
    const int n = selecao_.numQuarteiroes();
    ui->labelSelecao->setText(n == 0 ? QString("Seleção: nenhum quarteirão")
                                     : QString("Seleção: %1 quarteirões, %2 UCs").arg(n).arg(ucs));
}

int MainWindow::codigoDoCombo(bool* ok) const {
    // aceita "1 – Queda de energia" ou apenas "17"
    const QString txt = ui->comboTipoEvento->currentText().trimmed();
    const int cod = txt.section(' ', 0, 0).toInt(ok);
    if (*ok && (cod < 1 || cod > 255)) *ok = false;
    return cod;
}

void MainWindow::aoCriarEvento() {
    if (!emitindo()) {
        mensagem("Inicie a emissão (aba Emissão) antes de criar eventos.");
        return;
    }
    bool ok = false;
    const int codigo = codigoDoCombo(&ok);
    if (!ok) {
        mensagem("Tipo de evento inválido: use um código numérico de 1 a 255.");
        return;
    }
    const std::vector<uint16_t> qs = selecao_.quarteiroes();
    if (qs.empty()) {
        mensagem("Selecione ao menos um quarteirão no grid.");
        return;
    }
    const double p = ui->spinProb->value() / 100.0;
    const std::string desc = QString("%1 quarteirões do grid").arg(qs.size()).toStdString();
    std::string erro;
    const uint32_t id = ger_->criarEventoQuarteiroes(codigo, qs, p, desc, erro);
    if (id == 0) {
        mensagem("Erro: " + QString::fromStdString(erro));
        return;
    }
    uint32_t n = 0;
    for (const m5b::InfoEvento& e : ger_->listar())
        if (e.id == id) n = e.nUCs;
    mensagem(QString("Evento %1 criado: código %2, %3 UCs afetadas (p = %4 %)")
                 .arg(id).arg(codigo).arg(n).arg(p * 100.0, 0, 'f', 1));
    atualizarPeriodico();
}

// ---------------------------------------------------------------------------
// Aba "Visualizar/Apagar Eventos"
// ---------------------------------------------------------------------------
void MainWindow::construirAbaEventos() {
    auto* lay = new QVBoxLayout(ui->tabEventos);
    tabelaEventos_ = new QTableWidget(0, 5, ui->tabEventos);
    tabelaEventos_->setHorizontalHeaderLabels({"ID", "Código", "UCs", "Criado (s)", "Descrição"});
    tabelaEventos_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tabelaEventos_->setSelectionMode(QAbstractItemView::SingleSelection);
    tabelaEventos_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tabelaEventos_->verticalHeader()->setVisible(false);
    tabelaEventos_->horizontalHeader()->setStretchLastSection(true);
    btnApagar_ = new QPushButton("Apagar evento selecionado", ui->tabEventos);
    lay->addWidget(tabelaEventos_);
    lay->addWidget(btnApagar_);
    connect(btnApagar_, &QPushButton::clicked, this, &MainWindow::aoApagarEvento);
}

void MainWindow::recarregarEventos() {
    const std::vector<m5b::InfoEvento> lst = ger_ ? ger_->listar() : std::vector<m5b::InfoEvento>();
    tabelaEventos_->setRowCount(static_cast<int>(lst.size()));
    for (int i = 0; i < static_cast<int>(lst.size()); ++i) {
        const m5b::InfoEvento& e = lst[static_cast<size_t>(i)];
        tabelaEventos_->setItem(i, 0, new QTableWidgetItem(QString::number(e.id)));
        tabelaEventos_->setItem(i, 1, new QTableWidgetItem(QString::number(e.codigo)));
        tabelaEventos_->setItem(i, 2, new QTableWidgetItem(QString::number(e.nUCs)));
        tabelaEventos_->setItem(i, 3, new QTableWidgetItem(QString::number(e.tCriacaoMs / 1000.0, 'f', 1)));
        tabelaEventos_->setItem(i, 4, new QTableWidgetItem(QString::fromStdString(e.descricao)));
    }
}

void MainWindow::aoApagarEvento() {
    const int linha = tabelaEventos_->currentRow();
    if (!emitindo() || linha < 0) {
        mensagem("Selecione um evento ativo na tabela.");
        return;
    }
    const uint32_t id = tabelaEventos_->item(linha, 0)->text().toUInt();
    std::string erro;
    if (ger_->apagarEvento(id, erro)) mensagem(QString("Evento %1 apagado.").arg(id));
    else mensagem("Erro: " + QString::fromStdString(erro));
    atualizarPeriodico();
}

// ---------------------------------------------------------------------------
// Aba "Emissão"
// ---------------------------------------------------------------------------
void MainWindow::construirAbaEmissao() {
    auto* aba = new QWidget(ui->tabWidget);
    auto* form = new QFormLayout(aba);

    editDestino_ = new QLineEdit("127.0.0.1", aba);
    spinPorta_ = new QSpinBox(aba);
    spinPorta_->setRange(1024, 65535);
    spinPorta_->setValue(6001);
    spinPeriodo_ = new QSpinBox(aba);
    spinPeriodo_->setRange(1, 600);
    spinPeriodo_->setValue(60);
    spinPeriodo_->setSuffix(" s");
    spinDisp_ = new QSpinBox(aba);
    spinDisp_->setRange(0, 60);
    spinDisp_->setValue(10);
    spinDisp_->setSuffix(" s");
    spinRuido_ = new QDoubleSpinBox(aba);
    spinRuido_->setRange(0.0, 1.0);
    spinRuido_->setDecimals(4);
    spinRuido_->setValue(0.01);
    spinRuido_->setSuffix(" %");
    spinSemente_ = new QSpinBox(aba);
    spinSemente_->setRange(0, 2147483647);
    spinSemente_->setValue(static_cast<int>(topo_.semente()));

    btnGerar_ = new QPushButton("Gerar cadastro com esta semente", aba);
    btnExportar_ = new QPushButton("Exportar cadastro (CSV)...", aba);
    btnEmissao_ = new QPushButton("Iniciar emissão", aba);
    labelEstado_ = new QLabel(aba);
    labelStats_ = new QLabel(aba);
    labelStats_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    form->addRow("Destino (5a) - IP:", editDestino_);
    form->addRow("Porta UDP:", spinPorta_);
    form->addRow("Período da telemetria (Tper):", spinPeriodo_);
    form->addRow("Dispersão do pacote imediato (Tdisp):", spinDisp_);
    form->addRow("Ruído por pacote periódico:", spinRuido_);
    form->addRow("Semente do cadastro:", spinSemente_);
    form->addRow(btnGerar_);
    form->addRow(btnExportar_);
    form->addRow(btnEmissao_);
    form->addRow("Estado:", labelEstado_);
    form->addRow(labelStats_);

    ui->tabWidget->addTab(aba, "Emissão");
    connect(btnEmissao_, &QPushButton::clicked, this, &MainWindow::aoAlternarEmissao);
    connect(btnGerar_, &QPushButton::clicked, this, &MainWindow::aoGerarCadastro);
    connect(btnExportar_, &QPushButton::clicked, this, &MainWindow::aoExportarCadastro);
}

void MainWindow::atualizarBotoesEmissao() {
    const bool em = emitindo();
    btnEmissao_->setText(em ? "Parar emissão" : "Iniciar emissão");
    for (QWidget* w : std::initializer_list<QWidget*>{editDestino_, spinPorta_, spinPeriodo_, spinDisp_,
                                                      spinRuido_, spinSemente_, btnGerar_})
        w->setEnabled(!em);   // parâmetros só mudam com a emissão parada
}

void MainWindow::aoAlternarEmissao() {
    if (emitindo()) {
        ger_->parar();
        mensagem("Emissão encerrada. A verdade-terreno ficou em verdade_terreno.jsonl.");
        atualizarBotoesEmissao();
        atualizarPeriodico();
        return;
    }
    m5b::ConfigGerador cfg;
    cfg.destinoIp = editDestino_->text().trimmed().toStdString();
    cfg.destinoPorta = static_cast<uint16_t>(spinPorta_->value());
    cfg.periodoS = spinPeriodo_->value();
    cfg.dispersaoS = spinDisp_->value();
    cfg.pRuido = spinRuido_->value() / 100.0;
    cfg.semente = topo_.semente();
    cfg.dirSaida = QDir::currentPath().toStdString();
    auto novo = std::make_unique<m5b::Gerador>(topo_, cfg);
    std::string erro;
    if (!novo->iniciar(erro)) {
        mensagem("Erro ao iniciar a emissão: " + QString::fromStdString(erro), 10000);
        return;
    }
    ger_ = std::move(novo);
    versaoVista_ = ~0ULL;
    mensagem(QString("Emissão iniciada para %1:%2. Verdade-terreno em %3")
                 .arg(editDestino_->text().trimmed()).arg(spinPorta_->value()).arg(QDir::currentPath()),
             10000);
    atualizarBotoesEmissao();
    atualizarPeriodico();
}

void MainWindow::aoGerarCadastro() {
    if (emitindo()) return;
    ger_.reset();   // o gerador guarda uma referência para a topologia
    selecao_.limpar();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    topo_ = m5b::Topologia::gerar(static_cast<uint32_t>(spinSemente_->value()));
    QApplication::restoreOverrideCursor();
    ui->mapa->definirDados(&topo_, &selecao_);
    aoSelecaoAlterada();
    versaoVista_ = ~0ULL;
    atualizarPeriodico();
    mensagem(QString("Cadastro gerado: %1 UCs, hash %2")
                 .arg(topo_.numUCs()).arg(QString::fromStdString(m5b::Topologia::hashHex(topo_.hash()))));
}

void MainWindow::aoExportarCadastro() {
    const QString caminho = QFileDialog::getSaveFileName(this, "Exportar cadastro", "cadastro.csv",
                                                         "CSV (*.csv)");
    if (caminho.isEmpty()) return;
    std::string erro;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = topo_.salvarCSV(caminho.toStdString(), erro);
    QApplication::restoreOverrideCursor();
    mensagem(ok ? "Cadastro gravado em " + caminho : "Erro: " + QString::fromStdString(erro));
}

// ---------------------------------------------------------------------------
// Atualização periódica (timer de 400 ms, thread da GUI)
// ---------------------------------------------------------------------------
void MainWindow::atualizarPeriodico() {
    const m5b::EstadoGerador est = ger_ ? ger_->estado() : m5b::EstadoGerador::Inicializacao;
    labelEstado_->setText(QString::fromLatin1(m5b::nomeEstado(est)));
    btnApagar_->setEnabled(est == m5b::EstadoGerador::Emissao);
    atualizarBotoesEmissao();
    if (!ger_) {
        labelStats_->setText("Emissão parada.");
        if (tabelaEventos_->rowCount() != 0) tabelaEventos_->setRowCount(0);
        return;
    }
    const m5b::EstatGerador s = ger_->estatisticas();
    labelStats_->setText(
        QString("Pacotes: %1 (periódicos %2, imediatos %3, ruído %4)\n"
                "Taxa: %5 pkt/s    Erros de envio: %6\n"
                "Atraso máx.: %7 ms    Pacotes com atraso > 10 ms: %8 %\n"
                "Eventos ativos: %9")
            .arg(s.pacotes).arg(s.periodicos).arg(s.imediatos).arg(s.ruido)
            .arg(s.taxaPktS, 0, 'f', 0).arg(s.errosEnvio)
            .arg(s.atrasoMaxMs, 0, 'f', 1).arg(100.0 * s.fracAtrasoAcima10ms, 0, 'f', 3)
            .arg(s.eventosAtivos));
    if (ger_->versaoRegistro() != versaoVista_) {
        versaoVista_ = ger_->versaoRegistro();
        recarregarEventos();
    }
}

#include <QApplication>
#include <clocale>

#include "interface.hpp"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    // O Qt aplica o locale do sistema; em pt_BR o printf passaria a escrever "0,0" (JSON inválido).
    std::setlocale(LC_NUMERIC, "C");
    MainWindow janela;
    janela.show();
    return app.exec();
}

// A stand-in for qimgv.dll, for test_launcher.cpp. It writes down what it gets to see, the way the application
// would, and ends with a given exit code, with --wait not before its input does.
#include <QCoreApplication>
#include <QFile>
#include <corecrt_startup.h>
#include <cstdio>
#include <cstdlib>

static QFile report;

extern "C" __declspec(dllexport) int qimgv_main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    report.setFileName(QCoreApplication::applicationDirPath() + "/report.txt");
    if(!report.open(QIODevice::WriteOnly))
        return 1;
    for(QString const &argument : QCoreApplication::arguments().mid(1))
        report.write("argument " + argument.toUtf8() + '\n');
    // As in main.cpp, where the settings are saved like this.
    _crt_atexit([] {
        report.write("exit handler\n");
        report.close();
    });
    if(QCoreApplication::arguments().contains("--wait")) {
        report.flush();
        while(std::getchar() != EOF) {}
    }
    return 42;
}

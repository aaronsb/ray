#pragma once
#include <QCoreApplication>
#include <QProcess>
#include <cstdio>
#include <functional>

// At the first start with a new version of Ray, of the driver or of the card,
// this lets a second Ray build the pipelines of all other kinds of scenes, see
// prepareShaders(). It has no window and the lowest priority. A process can be
// ended at any moment, which a thread in the driver cannot, so neither the end
// of Ray nor another scene waits for it. The next start goes on where it was.
class ShaderPreparer {
  public:
    std::function<void(int done, int of)> tell; // of is 0 when it is over

    ~ShaderPreparer() {
        process.disconnect();
        process.kill();
        process.waitForFinished(1000);
    }
    // Once for each run of Ray. Later calls tell how far it is, to a new window.
    void start(const QByteArray& key) {
        if (key.isEmpty() || qEnvironmentVariable("RAY_PREPARE_SHADERS") == "0") return;
        if (asked) {
            if (of && tell) tell(done, of);
            return;
        }
        asked = true;
        const bool log = qEnvironmentVariableIsSet("RAY_LOG_SHADERS");
        process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        QObject::connect(&process, &QProcess::readyReadStandardOutput, &process, [this, log] {
            bool news = false;
            while (process.canReadLine()) {
                const auto line = process.readLine();
                int d = 0, o = 0;
                if (std::sscanf(line.constData(), "%d of %d", &d, &o) == 2) done = d, of = o, news = true;
                if (log) printf("Preparing shaders, %s", line.constData()), fflush(stdout); // with the names
            }
            if (news && tell) tell(done, of);
        });
        QObject::connect(&process, &QProcess::finished, &process, [this, log] {
            if (log) printf("Preparing shaders is over, exit %d\n", process.exitCode()), fflush(stdout);
            of = 0;
            if (tell) tell(0, 0);
        });
        process.start(QCoreApplication::applicationFilePath(), {"--prepare-shaders", QString::fromLatin1(key)});
    }

  private:
    QProcess process;
    int done = 0, of = 0;
    bool asked = false;
};

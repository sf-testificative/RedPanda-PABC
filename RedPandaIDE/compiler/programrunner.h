/*
 * Copyright (C) 2020-2022 Roy Qu (royqh1979@gmail.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#ifndef PROGRAMRUNNER_H
#define PROGRAMRUNNER_H

#include <QObject>
#include <QMutex>
#include <QStringList>
#include <QVector>
#include <memory>
#include "qt_utils/utils.h"
#include "../utils.h"
#include "../common.h"

enum RunProgramFlag {
    RPF_PAUSE_CONSOLE =     0x0001,
    RPF_REDIRECT_INPUT =    0x0002,
    RPF_ENABLE_VIRTUAL_TERMINAL_PROCESSING = 0x0004
};

class Runner;
struct OJProblem;
using POJProblem = std::shared_ptr<OJProblem>;
struct OJProblemCase;
using POJProblemCase = std::shared_ptr<OJProblemCase>;

/**
 * Owns the lifetime of the running user program (and of OJ problem case runs).
 *
 * It replaces the old compiler manager: it no longer knows how to compile
 * anything, it only starts/stops already built executables.
 */
class ProgramRunner : public QObject
{
    Q_OBJECT
public:
    explicit ProgramRunner(QObject *parent = nullptr);
    ProgramRunner(const ProgramRunner&)=delete;
    ProgramRunner& operator=(const ProgramRunner&)=delete;

    bool compiling();
    void setCompiling(bool compiling);

    bool running();

    void run(
            const QString& filename,
            const QString& arguments,
            const QString& workDir,
            const QStringList& extraBinDir);
    void runProblem(
            const QString& filename, const QString& arguments, const QString& workDir, POJProblemCase problemCase,
            const POJProblem& problem
            );
    void runProblem(const QString& filename, const QString& arguments, const QString& workDir, const QVector<POJProblemCase> &problemCases,
                    const POJProblem& problem
                    );
    void stopRun();
    void stopAllRunners();
    void stopPausing();

signals:
    void signalStopAllRunners();

private slots:
    void doRunProblem(const QString& filename, const QString& arguments, const QString& workDir, const QVector<POJProblemCase> &problemCases,
                      const POJProblem& problem
                      );
    void onRunnerTerminated();
    void onRunnerPausing();
private:
    bool mCompiling;
    Runner* mRunner;
    PNonExclusiveTemporaryFileOwner mTempFileOwner;
    QRecursiveMutex mRunnerMutex;
};

#endif // PROGRAMRUNNER_H

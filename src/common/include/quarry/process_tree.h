#pragma once

// Kills a QProcess together with everything it spawned. Header-only and internal: it is shared by
// quarry_core (MigrationRunner, DumpRunner) and quarry_ai (ClaudeRunner), and quarry_ai cannot
// link core (ARCHITECTURE §6.13), so it depends on Qt6::Core and the system headers only.
//
// Use: prepare() before QProcess::start(), adopt() from the `started` slot, kill() to stop it.
// Windows: a Job Object (closing it kills what is left). Unix: an own process group.

#include <QProcess>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
// clang-format off
// TlHelp32.h needs Windows.h first; sorting would break the Windows build.
#include <Windows.h>
#include <TlHelp32.h>
// clang-format on
#else
#include <csignal>
#include <unistd.h>
#endif

namespace quarry {

class ProcessTree
{
public:
    ProcessTree() = default;
    ProcessTree(const ProcessTree &) = delete;
    ProcessTree &operator=(const ProcessTree &) = delete;
    ~ProcessTree()
    {
#ifdef Q_OS_WIN
        if (m_job != nullptr)
            CloseHandle(m_job);
#endif
    }

    // Call before QProcess::start().
    static void prepare(QProcess &process)
    {
#ifdef Q_OS_WIN
        // Created suspended so that no child can be spawned before adopt() puts the process in
        // the job; adopt() resumes it. Hence adopt() MUST run once the process has started.
        process.setCreateProcessArgumentsModifier(
            [](QProcess::CreateProcessArguments *args) { args->flags |= CREATE_SUSPENDED; });
#else
        process.setChildProcessModifier([] { ::setsid(); });
#endif
    }

    // Call from the slot of QProcess::started.
    void adopt(QProcess &process)
    {
#ifdef Q_OS_WIN
        const DWORD pid = static_cast<DWORD>(process.processId());
        HANDLE job = CreateJobObjectW(nullptr, nullptr);
        if (job != nullptr) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION info {};
            info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info));
            HANDLE handle = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, pid);
            if (handle != nullptr) {
                if (AssignProcessToJobObject(job, handle))
                    m_job = job;
                CloseHandle(handle);
            }
            if (m_job == nullptr)
                CloseHandle(job);
        }
        resumeThreads(pid); // also when there is no job: the process must run either way
#else
        Q_UNUSED(process)
#endif
    }

    void kill(QProcess &process)
    {
#ifdef Q_OS_WIN
        if (m_job != nullptr)
            TerminateJobObject(m_job, 1);
#else
        const qint64 pid = process.processId();
        if (pid > 0)
            ::kill(static_cast<pid_t>(-pid), SIGKILL);
#endif
        process.kill();
    }

private:
#ifdef Q_OS_WIN
    static void resumeThreads(DWORD pid)
    {
        // QProcess does not expose the primary thread handle: find it by the owning process.
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snapshot == INVALID_HANDLE_VALUE)
            return;
        THREADENTRY32 entry {};
        entry.dwSize = sizeof(entry);
        for (BOOL ok = Thread32First(snapshot, &entry); ok; ok = Thread32Next(snapshot, &entry)) {
            if (entry.th32OwnerProcessID != pid)
                continue;
            if (HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME, FALSE, entry.th32ThreadID)) {
                ResumeThread(thread);
                CloseHandle(thread);
            }
        }
        CloseHandle(snapshot);
    }

    HANDLE m_job = nullptr;
#endif
};

} // namespace quarry

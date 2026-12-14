/*
 * spool.com: starts spool.exe in the console that started this program, waits for
 * it, and returns its exit code.
 *
 * spool.exe is a window program, and a shell does not wait for those or give them
 * its console. Typing "spool --version" or "spool --hw-report" in Command Prompt
 * or PowerShell finds spool.com first (.com comes before .exe in the order Windows
 * searches), so the text shows up in the console and the prompt waits for it. A
 * double-click on spool.exe, a shortcut, and a file association all go to spool.exe
 * directly, so no console window opens for them.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>

/* The command line without its first word: what follows the program name. The name
 * ends at the first space, or at the closing quote when it starts with one. */
static const wchar_t *after_program_name(const wchar_t *line)
{
    if (*line == L'"') {
        ++line;
        while (*line && *line != L'"')
            ++line;
        if (*line)
            ++line;
    } else {
        while (*line && *line != L' ' && *line != L'\t')
            ++line;
    }
    return line;
}

static void make_inheritable(HANDLE handle)
{
    if (handle && handle != INVALID_HANDLE_VALUE)
        SetHandleInformation(handle, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
}

int main(void)
{
    wchar_t self[32768];
    const DWORD length = GetModuleFileNameW(NULL, self, (DWORD)(sizeof(self) / sizeof(self[0])));
    if (length == 0 || length >= sizeof(self) / sizeof(self[0]))
        return 2;

    /* spool.com sits beside spool.exe: swap the extension. */
    wchar_t *slash = wcsrchr(self, L'\\');
    wchar_t *dot = wcsrchr(self, L'.');
    if (!dot || (slash && dot < slash))
        return 2;
    wcscpy(dot, L".exe");

    const wchar_t *rest = after_program_name(GetCommandLineW());
    const size_t size = wcslen(self) + wcslen(rest) + 4;
    wchar_t *command = (wchar_t *)HeapAlloc(GetProcessHeap(), 0, size * sizeof(wchar_t));
    if (!command)
        return 2;
    wcscpy(command, L"\"");
    wcscat(command, self);
    wcscat(command, L"\"");
    wcscat(command, rest);

    STARTUPINFOW startup;
    ZeroMemory(&startup, sizeof(startup));
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    make_inheritable(startup.hStdInput);
    make_inheritable(startup.hStdOutput);
    make_inheritable(startup.hStdError);

    PROCESS_INFORMATION process;
    ZeroMemory(&process, sizeof(process));
    if (!CreateProcessW(self, command, NULL, NULL, TRUE, 0, NULL, NULL, &startup, &process)) {
        const DWORD error = GetLastError();
        HeapFree(GetProcessHeap(), 0, command);
        wchar_t message[160];
        wsprintfW(message, L"spool.com: cannot start spool.exe (error %lu)\r\n", error);
        DWORD written = 0;
        WriteConsoleW(GetStdHandle(STD_ERROR_HANDLE), message, (DWORD)wcslen(message), &written, NULL);
        return 3;
    }
    HeapFree(GetProcessHeap(), 0, command);

    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return (int)code;
}

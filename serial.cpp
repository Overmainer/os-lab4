#include "serial.hpp"
#include <cstdio>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HANDLE g_port = INVALID_HANDLE_VALUE;

bool open_port(const std::string& name) {
    std::string path = "\\\\.\\" + name;
    g_port = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                         0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (g_port == INVALID_HANDLE_VALUE) return false;

    DCB dcb{};
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(g_port, &dcb)) { close_port(); return false; }

    dcb.BaudRate = CBR_9600;
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fParity = FALSE;
    dcb.fOutxCtsFlow = FALSE;
    dcb.fOutxDsrFlow = FALSE;
    dcb.fDsrSensitivity = FALSE;
    dcb.fOutX = FALSE;
    dcb.fInX = FALSE;
    dcb.fRtsControl = RTS_CONTROL_DISABLE;
    dcb.fDtrControl = DTR_CONTROL_DISABLE;
    dcb.fNull = FALSE;
    dcb.fAbortOnError = FALSE;

    if (!SetCommState(g_port, &dcb)) { close_port(); return false; }

    COMMTIMEOUTS tm{};
    tm.ReadIntervalTimeout = MAXDWORD;
    tm.ReadTotalTimeoutConstant = 200;
    tm.WriteTotalTimeoutConstant = 1000;
    if (!SetCommTimeouts(g_port, &tm)) { close_port(); return false; }

    return true;
}

int read_port(char* buf, int capacity) {
    if (g_port == INVALID_HANDLE_VALUE) return -1;
    DWORD n = 0;
    if (!ReadFile(g_port, buf, static_cast<DWORD>(capacity), &n, nullptr)) {
        return -1;
    }
    return static_cast<int>(n);
}

bool write_all(const char* buf, int size) {
    if (g_port == INVALID_HANDLE_VALUE) return false;
    int offset = 0;
    while (offset < size) {
        DWORD written = 0;
        if (!WriteFile(g_port, buf + offset, static_cast<DWORD>(size - offset), &written, nullptr)) {
            return false;
        }
        if (written == 0) return false;
        offset += static_cast<int>(written);
    }
    return true;
}

void close_port() {
    if (g_port != INVALID_HANDLE_VALUE) {
        CloseHandle(g_port);
        g_port = INVALID_HANDLE_VALUE;
    }
}

#else
#include <fcntl.h>
#include <unistd.h>
#include <termios.h>
#include <poll.h>
#include <cerrno>

static int g_fd = -1;

bool open_port(const std::string& name) {
    g_fd = open(name.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (g_fd < 0) return false;

    termios tty{};
    if (tcgetattr(g_fd, &tty) != 0) { close_port(); return false; }

    cfmakeraw(&tty);
    cfsetispeed(&tty, B9600);
    cfsetospeed(&tty, B9600);
    tty.c_cflag &= ~(CSIZE | PARENB | CSTOPB);
    tty.c_cflag |= CS8 | CLOCAL | CREAD;
#ifdef CRTSCTS
    tty.c_cflag &= ~CRTSCTS;
#endif
    tty.c_iflag &= ~(IXON | IXOFF | IXANY);
    tty.c_cc[VMIN] = 0;
    tty.c_cc[VTIME] = 0;

    if (tcsetattr(g_fd, TCSANOW, &tty) != 0) { close_port(); return false; }
    return true;
}

int read_port(char* buf, int capacity) {
    if (g_fd < 0) return -1;
    pollfd item{g_fd, POLLIN, 0};
    int r = poll(&item, 1, 200);
    if (r < 0) return (errno == EINTR) ? 0 : -1;
    if (r == 0) return 0;
    if (item.revents & (POLLERR | POLLHUP | POLLNVAL)) return -1;
    if (!(item.revents & POLLIN)) return 0;

    ssize_t n = read(g_fd, buf, static_cast<size_t>(capacity));
    if (n < 0) {
        return (errno == EAGAIN || errno == EINTR) ? 0 : -1;
    }
    return static_cast<int>(n);
}

bool write_all(const char* buf, int size) {
    if (g_fd < 0) return false;
    int offset = 0;
    while (offset < size) {
        ssize_t w = write(g_fd, buf + offset, static_cast<size_t>(size - offset));
        if (w > 0) {
            offset += static_cast<int>(w);
            continue;
        }
        if (w == 0) return false;
        if (errno == EINTR) continue;
        if (errno == EAGAIN) {
            pollfd item{g_fd, POLLOUT, 0};
            int r = poll(&item, 1, 1000);
            if (r <= 0 || (item.revents & (POLLERR | POLLHUP | POLLNVAL))) return false;
            continue;
        }
        return false;
    }
    return true;
}

void close_port() {
    if (g_fd >= 0) {
        close(g_fd);
        g_fd = -1;
    }
}
#endif

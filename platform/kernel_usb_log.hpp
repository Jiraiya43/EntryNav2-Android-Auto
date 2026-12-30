// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// What the kernel said about the phone's USB port, for the lines that say how a connection over the cable began and
// ended: a socket switched off for interference, a phone that no longer answers, another program's reset. Its owner
// would need SSH and dmesg for it otherwise. Read only: each reader of /dev/kmsg has its own place in the kernel's log
// and takes nothing from it. Never the phone's name or serial number.
#ifndef ENTRY_AAD_PLATFORM_KERNEL_USB_LOG_HPP
#define ENTRY_AAD_PLATFORM_KERNEL_USB_LOG_HPP

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <string>
#include <vector>

namespace evo {

// From now on only: what the kernel said before is not about this service.
inline int openKernelLog() {
    const int fd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd >= 0) {
        lseek(fd, 0, SEEK_END);
    }
    return fd;
}

class KernelUsbLog {
public:
    static const size_t kKept = 3, kLongest = 120;

    // Takes the descriptor: one record per read, "6,1234,5678901,-;usb 3-1: USB disconnect, device number 84\n" then
    // lines about the device. -1: nothing is ever said.
    explicit KernelUsbLog(int fd) : fd_(fd), left_(false) {}
    ~KernelUsbLog() {
        if (fd_ >= 0) {
            close(fd_);
        }
    }

    // Reads all that came since the last call and keeps what is about that port ("3-1").
    void gather(const std::string& port) {
        char record[8192];  // the kernel's longest
        for (unsigned i = 0; fd_ >= 0 && i < kMostRecords; ++i) {
            const ssize_t n = read(fd_, record, sizeof(record));
            if (n > 0) {
                keep(std::string(record, static_cast<size_t>(n)), port);
            } else if (n == 0 || (errno != EPIPE && errno != EINTR && errno != EINVAL)) {
                return;  // nothing more for now; EPIPE: older records are gone, the next read has the oldest left
            }
        }
    }

    // The port lost its device since the last take().
    bool left() const { return left_; }

    // The last messages kept, quoted, and forgets them; "" without any. ended: a device that left is worth a word when
    // a connection ends, not when one begins, as every phone leaves the bus once to come back as an accessory.
    std::string take(bool ended) {
        std::string text;
        for (size_t i = 0; i < kept_.size(); ++i) {
            if (ended || !isLeaving(kept_[i])) {
                text += (text.empty() ? "\"" : ", \"") + kept_[i] + "\"";
            }
        }
        kept_.clear();
        left_ = false;
        return text;
    }

private:
    static const unsigned kMostRecords = 20000;  // more than the kernel's log holds

    KernelUsbLog(const KernelUsbLog&);
    KernelUsbLog& operator=(const KernelUsbLog&);

    static bool starts(const std::string& text, const std::string& with) {
        return text.compare(0, with.size(), with) == 0;
    }
    static bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }
    static bool isLeaving(const std::string& message) { return has(message, "USB disconnect"); }

    // About the port's device, one behind it, a hub of its bus, or the controller.
    static bool isAbout(const std::string& message, const std::string& port) {
        return starts(message, "usb " + port + ":") || starts(message, "usb " + port + ".") ||
               starts(message, "hub " + port.substr(0, port.find('-') + 1)) || starts(message, "xhci");
    }
    // A device that arrives, and what it says of itself.
    static bool isArrival(const std::string& message) {
        return has(message, ": new ") || has(message, ": New USB device") || has(message, ": Product:") ||
               has(message, ": Manufacturer:") || has(message, ": SerialNumber:");
    }

    // BMW Apps' thread tries to read the phone ten times a second for as long as it is an accessory. The kernel turns
    // it away while our connection holds the interface, and says so each time: it has no part in how a connection ends.
    static bool isTurnedAwayReader(const std::string& message) {
        return has(message, "(AndrChkOpSes) did not claim interface");
    }

    void keep(const std::string& record, const std::string& port) {
        const size_t at = record.find(';');
        if (at == std::string::npos) {
            return;
        }
        std::string message = record.substr(at + 1, record.find('\n') - at - 1);
        if (!isAbout(message, port) || isArrival(message) || isTurnedAwayReader(message)) {
            return;
        }
        if (isLeaving(message) && starts(message, "usb " + port + ":")) {
            left_ = true;
        }
        if (message.size() > kLongest) {
            message.resize(kLongest);
        }
        const std::vector<std::string>::iterator same = std::find(kept_.begin(), kept_.end(), message);
        if (same != kept_.end()) {
            kept_.erase(same);  // said again: once, at its last place
        } else if (kept_.size() == kKept) {
            kept_.erase(kept_.begin());
        }
        kept_.push_back(message);
    }

    int fd_;
    bool left_;
    std::vector<std::string> kept_;
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_KERNEL_USB_LOG_HPP

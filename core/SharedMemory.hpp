#pragma once

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <memory>
#include <stdexcept>
#include <type_traits>


template <class T> class SharedMemory {
    public:
        explicit SharedMemory(int descriptor = -1) {
            static_assert(std::is_trivially_destructible_v<T>);
            const bool create = descriptor == -1;
            fd = create ? memfd_create("Unhuman", MFD_CLOEXEC | MFD_ALLOW_SEALING) : descriptor;
            constexpr int seals = F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL;
            struct stat info{};
            if (fd < 0 || (create && (posix_fallocate(fd, 0, sizeof(T)) || fcntl(fd, F_ADD_SEALS, seals))) ||
                fstat(fd, &info) || info.st_size != sizeof(T) || fcntl(fd, F_GET_SEALS) != seals) {
                if (fd >= 0)
                    close(fd);
                throw std::runtime_error("Invalid or exhausted shared memory");
            }
            auto *address = mmap(nullptr, sizeof(T), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (address == MAP_FAILED) {
                close(fd);
                throw std::runtime_error("Cannot map shared memory");
            }
            value = static_cast<T *>(address);
            if (create)
                std::construct_at(value);
        }

        ~SharedMemory() {
            munmap(value, sizeof(T));
            close(fd);
        }

        SharedMemory(const SharedMemory &) = delete;
        SharedMemory &operator=(const SharedMemory &) = delete;

        T &get() const noexcept {
            return *value;
        }

        int descriptor() const noexcept {
            return fd;
        }

    private:
        T *value;
        int fd;
};

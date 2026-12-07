#include <openssl/sha.h>
#include <filesystem>
#include <iostream>
#include <map>
#include <string>
#include <vector>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <cerrno>
#include <cstring>

namespace fs = std::filesystem;

static std::string sha1_file(const fs::path& p) {
    int fd = ::open(p.c_str(), O_RDONLY);
    if (fd < 0) return "";

    SHA_CTX ctx;
    SHA1_Init(&ctx);

    char buf[65536];
    ssize_t n;
    while ((n = ::read(fd, buf, sizeof(buf))) > 0)
        SHA1_Update(&ctx, buf, n);

    ::close(fd);
    if (n < 0) return "";

    unsigned char d[SHA_DIGEST_LENGTH];
    SHA1_Final(d, &ctx);

    static const char* h = "0123456789abcdef";
    std::string s(SHA_DIGEST_LENGTH * 2, '0');
    for (int i = 0; i < SHA_DIGEST_LENGTH; ++i) {
        s[2*i]   = h[d[i] >> 4];
        s[2*i+1] = h[d[i] & 0xF];
    }
    return s;
}

int main(int argc, char** argv) {
    if (argc != 2)
        return 1;
    fs::path root = argv[1];

    std::vector<fs::path> files;
    std::error_code ec;
    fs::recursive_directory_iterator i(root, fs::directory_options::skip_permission_denied, ec), end;
    for (; i != end; i.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }
        std::error_code e2;
        auto st = i->symlink_status(e2);
        if (e2 || !fs::is_regular_file(st))
            continue;
        files.push_back(i->path());
    }

    std::vector<std::string> hashes(files.size());
    for (size_t i = 0; i < files.size(); ++i) {
        std::string h = sha1_file(files[i]);
        if (h.empty())
            std::cerr << "Ошибка, неудается получиться хеш файла: " << files[i] << "\n";
        hashes[i] = h;
    }

    std::map<std::string, std::pair<fs::path, dev_t>> standard;
    size_t linked = 0;

    for (size_t i = 0; i < files.size(); ++i) {
        if (hashes[i].empty())
            continue;

        const fs::path& p = files[i];
        struct stat s;
        if (::stat(p.c_str(), &s) != 0)
            continue;

        auto it = standard.find(hashes[i]);
        if (it == standard.end()) {
            standard[hashes[i]] = {p, s.st_dev};
            continue;
        }

        const fs::path& orig = it->second.first;
        if (it->second.second != s.st_dev) {
            std::cerr << "Пропуск (разные файловые системы): " << p << "\n";
            continue;
        }

        fs::path tmp = p;
        tmp += ".tmp_link";

        if (::link(orig.c_str(), tmp.c_str()) == 0 && ::rename(tmp.c_str(), p.c_str()) == 0) {
            std::cout << p << " -> " << orig << "\n";
            ++linked;
        } else {
            std::cerr << "Ошибка: " << p << ": " << std::strerror(errno) << "\n";
            ::unlink(tmp.c_str());
        }
    }

    std::cout << "Сделлано ссылок: " << linked << "\n";
    return 0;
}

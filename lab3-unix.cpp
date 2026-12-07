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
    if (argc != 2) {
        std::cerr << "Usage: " << argv[0] << " <dir>\n";
        return 1;
    }
    fs::path root = argv[1];

    std::map<uintmax_t, std::vector<fs::path>> bySize;
    std::error_code ec;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
    for (; it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        std::error_code e2;
        auto st = it->symlink_status(e2);
        if (e2 || !fs::is_regular_file(st)) continue;
        uintmax_t sz = it->file_size(e2);
        if (e2) continue;
        bySize[sz].push_back(it->path());
    }

    std::map<std::string, std::pair<fs::path, dev_t>> seen;
    size_t linked = 0;

    for (auto& [size, group] : bySize) {
        if (group.size() < 2) continue;
        for (auto& p : group) {
            std::string h = sha1_file(p);
            if (h.empty()) continue;

            struct stat s;
            if (::stat(p.c_str(), &s) != 0) continue;

            auto it2 = seen.find(h);
            if (it2 == seen.end()) {
                seen[h] = {p, s.st_dev};
                continue;
            }

            const fs::path& orig = it2->second.first;
            dev_t origDev = it2->second.second;

            if (origDev != s.st_dev) {
                std::cerr << "skip (different fs): " << p << "\n";
                continue;
            }

            fs::path tmp = p;
            tmp += ".tmp_link";
            ::unlink(tmp.c_str());
            if (::link(orig.c_str(), tmp.c_str()) == 0 &&
                ::rename(tmp.c_str(), p.c_str()) == 0) {
                std::cout << p << " -> " << orig << "\n";
                ++linked;
            } else {
                ::unlink(tmp.c_str());
                std::cerr << "fail: " << p << ": " << std::strerror(errno) << "\n";
            }
        }
    }

    std::cout << "Linked: " << linked << "\n";
    return 0;
}

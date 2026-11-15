// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "sd_card.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <mutex>

#include <M5Unified.h>
#include <dirent.h>
#include <driver/sdspi_host.h>
#include <esp_log.h>
#include <esp_vfs_fat.h>
#include <sdmmc_cmd.h>
#include <sys/stat.h>
#include <unistd.h>

namespace stackchan::app::sd {

namespace {

constexpr const char* kTag = "sd";
constexpr gpio_num_t kPinCs = GPIO_NUM_4; // CoreS3 TF card CS
constexpr int kFreqKhz = 20000;

std::recursive_mutex g_mutex; // mount state
sdmmc_card_t* g_card = nullptr;
std::string g_summary = "No card"; // Settings reads it on the render task: no card I/O there

// The LCD's SPI host (M5GFX picks it while autodetecting the board).
spi_host_device_t lcd_host()
{
    if (auto* bus = static_cast<lgfx::Bus_SPI*>(M5.Display.getPanel()->getBus())) {
        return bus->config().spi_host;
    }
    return SPI2_HOST;
}

void clear_dir(const std::string& dir)
{
    DIR* d = opendir(dir.c_str());
    if (d == nullptr) return;
    while (dirent* e = readdir(d)) {
        const std::string p = dir + "/" + e->d_name;
        if (e->d_type == DT_DIR) {
            clear_dir(p);
            rmdir(p.c_str());
        } else {
            unlink(p.c_str());
        }
    }
    closedir(d);
}

} // namespace

const char* describe(Error e)
{
    switch (e) {
    case Error::NoCard: return "No SD card";
    case Error::NotFound: return "Not found";
    case Error::Io: return "SD card error (full?)";
    }
    return "?";
}

tl::expected<void, Error> make_dirs(const std::string& path)
{
    for (std::size_t i = std::string{kRoot}.size() + 1; i <= path.size(); ++i) {
        if (i == path.size() || path[i] == '/') {
            const std::string part = path.substr(0, i);
            if (mkdir(part.c_str(), 0775) != 0 && errno != EEXIST) {
                ESP_LOGW(kTag, "mkdir %s: errno %d", part.c_str(), errno);
                return tl::unexpected(Error::Io);
            }
        }
    }
    return {};
}

tl::expected<void, Error> mount()
{
    std::lock_guard lock{g_mutex};
    if (g_card != nullptr) return {};

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = lcd_host();
    host.max_freq_khz = kFreqKhz;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.gpio_cs = kPinCs;
    slot.host_id = static_cast<spi_host_device_t>(host.slot);
    esp_vfs_fat_sdmmc_mount_config_t mc{};
    mc.format_if_mount_failed = false; // never wipe someone's card
    mc.max_files = 6; // a song playing, its cover, a folder listing, an upload
    mc.allocation_unit_size = 16 * 1024;

    // The bus is already up (lgfx initialised it for the LCD); this only adds
    // the card as a second device on it.
    const esp_err_t err = esp_vfs_fat_sdspi_mount(kRoot, &host, &slot, &mc, &g_card);
    if (err != ESP_OK) {
        g_card = nullptr;
        g_summary = "No card";
        ESP_LOGW(kTag, "no card mounted: %s", esp_err_to_name(err));
        return tl::unexpected(Error::NoCard);
    }
    ESP_LOGI(kTag, "mounted %s: %s, %llu MB, %u kHz", kRoot, g_card->cid.name,
             static_cast<unsigned long long>(total_bytes() >> 20),
             static_cast<unsigned>(g_card->max_freq_khz));
    (void)make_dirs(kStickers);
    (void)make_dirs(kTmp);
    (void)make_dirs(kMusic);
    (void)make_dirs(kVideos);
    clear_dir(kTmp);
    refresh_summary();
    return {};
}

bool mounted()
{
    std::lock_guard lock{g_mutex};
    return g_card != nullptr;
}

std::uint64_t total_bytes()
{
    std::uint64_t total = 0, free = 0;
    if (!mounted() || esp_vfs_fat_info(kRoot, &total, &free) != ESP_OK) return 0;
    return total;
}

std::uint64_t free_bytes()
{
    std::uint64_t total = 0, free = 0;
    if (!mounted() || esp_vfs_fat_info(kRoot, &total, &free) != ESP_OK) return 0;
    return free;
}

std::string summary()
{
    std::lock_guard lock{g_mutex};
    return g_summary;
}

void refresh_summary()
{
    std::string s = "No card";
    if (mounted()) {
        std::uint64_t total = 0, free = 0;
        if (esp_vfs_fat_info(kRoot, &total, &free) == ESP_OK) {
            char buf[48];
            std::snprintf(buf, sizeof(buf), "%.1f GB free of %.1f GB", static_cast<double>(free) / 1e9,
                          static_cast<double>(total) / 1e9);
            s = buf;
        } else {
            s = "Card error";
        }
    }
    std::lock_guard lock{g_mutex};
    g_summary = std::move(s);
}

tl::expected<std::vector<Entry>, Error> list(const std::string& dir)
{
    if (!mounted()) return tl::unexpected(Error::NoCard);
    DIR* d = opendir(dir.c_str());
    if (d == nullptr) return tl::unexpected(Error::NotFound);
    std::vector<Entry> out;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] == '.') continue; // ., .., and macOS litter
        Entry en{e->d_name, e->d_type == DT_DIR, 0};
        if (!en.dir) {
            struct stat st{};
            if (stat((dir + "/" + en.name).c_str(), &st) == 0) en.size = static_cast<std::uint32_t>(st.st_size);
        }
        out.push_back(std::move(en));
    }
    closedir(d);
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.name < b.name; });
    return out;
}

tl::expected<std::vector<std::uint8_t>, Error> read_file(const std::string& path, std::size_t max_bytes)
{
    if (!mounted()) return tl::unexpected(Error::NoCard);
    FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) return tl::unexpected(Error::NotFound);
    struct stat st{};
    if (stat(path.c_str(), &st) != 0 || static_cast<std::size_t>(st.st_size) > max_bytes) {
        std::fclose(f);
        return tl::unexpected(Error::Io);
    }
    std::vector<std::uint8_t> data(static_cast<std::size_t>(st.st_size));
    const std::size_t n = std::fread(data.data(), 1, data.size(), f);
    std::fclose(f);
    if (n != data.size()) return tl::unexpected(Error::Io);
    return data;
}

tl::expected<void, Error> write_file(const std::string& path, std::span<const std::uint8_t> data)
{
    if (!mounted()) return tl::unexpected(Error::NoCard);
    const std::string part = path + ".part";
    FILE* f = std::fopen(part.c_str(), "wb");
    if (f == nullptr) return tl::unexpected(Error::Io);
    const std::size_t n = std::fwrite(data.data(), 1, data.size(), f);
    const bool ok = n == data.size() && std::fflush(f) == 0 && fsync(fileno(f)) == 0;
    std::fclose(f);
    if (!ok) {
        unlink(part.c_str());
        return tl::unexpected(Error::Io);
    }
    unlink(path.c_str()); // FAT rename won't replace
    if (rename(part.c_str(), path.c_str()) != 0) return tl::unexpected(Error::Io);
    return {};
}

tl::expected<void, Error> remove(const std::string& path)
{
    if (!mounted()) return tl::unexpected(Error::NoCard);
    struct stat st{};
    if (stat(path.c_str(), &st) != 0) return tl::unexpected(Error::NotFound);
    if (S_ISDIR(st.st_mode)) {
        clear_dir(path);
        return rmdir(path.c_str()) == 0 ? tl::expected<void, Error>{} : tl::unexpected(Error::Io);
    }
    return unlink(path.c_str()) == 0 ? tl::expected<void, Error>{} : tl::unexpected(Error::Io);
}

bool safe_path(const std::string& path)
{
    const std::string root = std::string{kRoot};
    if (path.compare(0, root.size(), root) != 0) return false;
    if (path.size() > root.size() && path[root.size()] != '/') return false;
    return path.find("..") == std::string::npos;
}

} // namespace stackchan::app::sd

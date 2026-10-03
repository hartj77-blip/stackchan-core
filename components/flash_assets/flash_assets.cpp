// SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
// SPDX-License-Identifier: BSL-1.0

#include "flash_assets/flash_assets.hpp"

#include <array>
#include <cstring>
#include <vector>

#include <esp_log.h>
#include <esp_partition.h>
#include <esp_rom_crc.h>

namespace stackchan::flash_assets {

namespace {

constexpr const char* kTag = "flash_assets";
constexpr const char* kPartitionLabel = "assets";
constexpr std::array<char, 4> kMagic{'S', 'C', 'A', '1'};
constexpr std::size_t kNameLen = 32;
constexpr std::size_t kHeaderSize = 8;
constexpr std::size_t kEntrySize = kNameLen + 12;

struct Blob {
    std::string_view name;
    std::span<const std::uint8_t> data;
};

std::uint32_t read_u32(const std::uint8_t* p)
{
    std::uint32_t v;
    std::memcpy(&v, p, sizeof v);
    return v;
}

// Mapping is a cache/MMU operation, not a flash read, so this is safe from
// any task; the CRC pass then reads through the cache like any rodata.
std::vector<Blob> load()
{
    std::vector<Blob> blobs;
    const esp_partition_t* part =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, kPartitionLabel);
    if (part == nullptr) {
        ESP_LOGW(kTag, "no '%s' partition (old partition table?)", kPartitionLabel);
        return blobs;
    }

    const void* mapped = nullptr;
    esp_partition_mmap_handle_t handle;
    if (esp_err_t err = esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &mapped, &handle);
        err != ESP_OK) {
        ESP_LOGE(kTag, "mmap failed: %s", esp_err_to_name(err));
        return blobs;
    }
    // Never unmapped: the spans handed out point into this mapping.
    const auto* base = static_cast<const std::uint8_t*>(mapped);
    const std::size_t size = part->size;

    if (std::memcmp(base, kMagic.data(), kMagic.size()) != 0) {
        ESP_LOGW(kTag, "'%s' partition is empty — run `make flash` to write it", kPartitionLabel);
        return blobs;
    }
    const std::uint32_t count = read_u32(base + 4);
    if (count > (size - kHeaderSize) / kEntrySize) {
        ESP_LOGE(kTag, "bad blob count %u", static_cast<unsigned>(count));
        return blobs;
    }

    for (std::size_t i = 0; i < count; ++i) {
        const std::uint8_t* entry = base + kHeaderSize + i * kEntrySize;
        const auto* name_ptr = reinterpret_cast<const char*>(entry);
        const std::string_view name{name_ptr, strnlen(name_ptr, kNameLen)};
        const std::uint32_t offset = read_u32(entry + kNameLen);
        const std::uint32_t length = read_u32(entry + kNameLen + 4);
        const std::uint32_t crc = read_u32(entry + kNameLen + 8);
        if (offset > size || length > size - offset) {
            ESP_LOGE(kTag, "%.*s: out of bounds", static_cast<int>(name.size()), name.data());
            continue;
        }
        if (esp_rom_crc32_le(0, base + offset, length) != crc) {
            ESP_LOGE(kTag, "%.*s: CRC mismatch", static_cast<int>(name.size()), name.data());
            continue;
        }
        blobs.push_back({name, {base + offset, length}});
        ESP_LOGI(kTag, "%.*s: %u bytes", static_cast<int>(name.size()), name.data(),
                 static_cast<unsigned>(length));
    }
    return blobs;
}

const std::vector<Blob>& blobs()
{
    static const std::vector<Blob> loaded = load();
    return loaded;
}

} // namespace

void init()
{
    blobs();
}

std::optional<std::span<const std::uint8_t>> find(std::string_view name)
{
    for (const auto& blob : blobs()) {
        if (blob.name == name) {
            return blob.data;
        }
    }
    return std::nullopt;
}

} // namespace stackchan::flash_assets

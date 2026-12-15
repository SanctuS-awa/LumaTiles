#include "Corrections.h"
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <span>

namespace luma {
namespace {
namespace fs = std::filesystem;
using Hash = std::array<uint8_t, 32>;
constexpr uint32_t limit = 64, maxChars = 32767, version = 0x01434d4c; // LMC 1
constexpr int maxOffset = 120000;
constexpr size_t maxBytes = 8 + sizeof(Hash) + limit*(sizeof(Hash) + 8 + maxChars*sizeof(wchar_t));

bool hash(std::span<const uint8_t> bytes, Hash& result) {
    return BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(bytes.data()),
                      static_cast<ULONG>(bytes.size()), result.data(), static_cast<ULONG>(result.size())) >= 0;
}
void append(Bytes& b, const void* value, size_t size) {
    auto start = static_cast<const uint8_t*>(value);
    b.insert(b.end(), start, start + size);
}
bool key(const Track& t, Hash& result) {
    if (t.demo || t.title.empty()) return false;
    Bytes bytes;
    for (auto field : {&t.title, &t.artist, &t.album}) {
        if (field->size() > maxChars) return false;
        auto length = uint32_t(field->size());
        append(bytes, &length, sizeof(length));
        append(bytes, field->data(), length * sizeof(wchar_t));
    }
    return hash(bytes, result);
}
bool validFile(const fs::path& file) {
    if (file.empty()) return true;
    if (!file.is_absolute() || file.native().size() > maxChars || file.native().find(L'\0') != std::wstring::npos)
        return false;
    auto ext = file.extension();
    return !_wcsicmp(ext.c_str(), L".lrc") || !_wcsicmp(ext.c_str(), L".yrc");
}
bool replace(const fs::path& path, const Bytes& data) {
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    if (error) return false;
    auto temp = path;
    temp += L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64()) + L".tmp";
    HANDLE h = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool complete = WriteFile(h, data.data(), DWORD(data.size()), &written, nullptr)
                 && written == data.size() && FlushFileBuffers(h);
    CloseHandle(h);
    if (complete && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    DeleteFileW(temp.c_str());
    return false;
}
}

void Corrections::open(const fs::path& folder) {
    records.clear();
    path = folder.empty() ? fs::path{} : folder / L"corrections.dat";
    if (path.empty()) return;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    auto length = in.tellg();
    if (length < std::streamoff(8 + sizeof(Hash)) || length > std::streamoff(maxBytes)) return;
    Bytes bytes(static_cast<size_t>(length));
    if (!in.seekg(0).read(reinterpret_cast<char*>(bytes.data()), length)) return;
    auto body = std::span<const uint8_t>(bytes).first(bytes.size() - sizeof(Hash));
    Hash check{};
    if (!hash(body, check) || std::memcmp(check.data(), bytes.data() + body.size(), check.size())) return;
    auto read = [&](void* dest, size_t size) {
        if (size > body.size()) return false;
        std::memcpy(dest, body.data(), size);
        body = body.subspan(size);
        return true;
    };
    uint32_t magic = 0, count = 0;
    if (!read(&magic, 4) || magic != version || !read(&count, 4) || count > limit) return;
    decltype(records) parsed;
    for (uint32_t i = 0; i < count; ++i) {
        Hash id{};
        int offset = 0;
        uint32_t chars = 0;
        if (!read(id.data(), id.size()) || !read(&offset, 4) || offset < -maxOffset || offset > maxOffset ||
            !read(&chars, 4) || chars > maxChars || (!chars && !offset)) return;
        std::wstring file(chars, L'\0');
        if (!read(file.data(), chars * sizeof(wchar_t)) || !validFile(file)) return;
        parsed.emplace_back(id, Correction{offset, file});
    }
    if (body.empty()) records.swap(parsed);
}

Correction Corrections::get(const Track& track) {
    Hash id{};
    if (key(track, id))
        for (const auto& [stored, correction] : records) if (stored == id) return correction;
    return {};
}

bool Corrections::set(const Track& track, const Correction& value) {
    Hash id{};
    if (path.empty() || !key(track, id) || !validFile(value.file)) return false;
    auto next = records;
    auto removed = std::erase_if(next, [&](const auto& row) { return row.first == id; });
    if (value.offset || !value.file.empty()) {
        next.emplace_back(id, Correction{std::clamp(value.offset, -maxOffset, maxOffset), value.file});
        if (next.size() > limit) next.erase(next.begin());
    } else if (!removed) return true;

    Bytes bytes;
    uint32_t count = uint32_t(next.size());
    append(bytes, &version, 4);
    append(bytes, &count, 4);
    for (const auto& [stored, correction] : next) {
        uint32_t chars = uint32_t(correction.file.native().size());
        append(bytes, stored.data(), stored.size());
        append(bytes, &correction.offset, 4);
        append(bytes, &chars, 4);
        append(bytes, correction.file.c_str(), chars * sizeof(wchar_t));
    }
    Hash check{};
    if (!hash(bytes, check)) return false;
    append(bytes, check.data(), check.size());
    if (!replace(path, bytes)) return false;
    records.swap(next);
    return true;
}
}

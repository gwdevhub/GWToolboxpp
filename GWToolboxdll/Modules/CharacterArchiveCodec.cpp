#include <Modules/CharacterArchiveCodec.h>

#include <charconv>
#include <sstream>

namespace QuestProgress::Archive {
namespace {

std::string_view Trim(std::string_view value)
{
    while (!value.empty() && (value.front() == ' ' || value.front() == '\t' || value.front() == '\r' || value.front() == '\n')) {
        value.remove_prefix(1);
    }
    while (!value.empty() && (value.back() == ' ' || value.back() == '\t' || value.back() == '\r' || value.back() == '\n')) {
        value.remove_suffix(1);
    }
    return value;
}

bool ExtractStringField(std::string_view object, std::string_view key, std::string* out)
{
    const std::string needle = "\"" + std::string(key) + "\"";
    const auto key_pos = object.find(needle);
    if (key_pos == std::string_view::npos) {
        return false;
    }
    auto pos = object.find(':', key_pos + needle.size());
    if (pos == std::string_view::npos) {
        return false;
    }
    ++pos;
    while (pos < object.size() && (object[pos] == ' ' || object[pos] == '\t')) {
        ++pos;
    }
    if (pos >= object.size() || object[pos] != '"') {
        return false;
    }
    ++pos;
    std::string value;
    while (pos < object.size()) {
        const char ch = object[pos++];
        if (ch == '\\' && pos < object.size()) {
            const char esc = object[pos++];
            switch (esc) {
                case '"':
                case '\\':
                case '/':
                    value.push_back(esc);
                    break;
                case 'n':
                    value.push_back('\n');
                    break;
                case 'r':
                    value.push_back('\r');
                    break;
                case 't':
                    value.push_back('\t');
                    break;
                default:
                    value.push_back(esc);
                    break;
            }
            continue;
        }
        if (ch == '"') {
            *out = std::move(value);
            return true;
        }
        value.push_back(ch);
    }
    return false;
}

bool ExtractIntField(std::string_view object, std::string_view key, int* out)
{
    const std::string needle = "\"" + std::string(key) + "\"";
    const auto key_pos = object.find(needle);
    if (key_pos == std::string_view::npos) {
        return false;
    }
    auto pos = object.find(':', key_pos + needle.size());
    if (pos == std::string_view::npos) {
        return false;
    }
    ++pos;
    while (pos < object.size() && (object[pos] == ' ' || object[pos] == '\t')) {
        ++pos;
    }
    long long value = 0;
    const auto* begin = object.data() + pos;
    const auto* end = object.data() + object.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value);
    if (ec != std::errc{}) {
        return false;
    }
    *out = static_cast<int>(value);
    return true;
}

bool ExtractOptionalUIntField(std::string_view object, std::string_view key, std::optional<uint32_t>* out)
{
    const std::string needle = "\"" + std::string(key) + "\"";
    const auto key_pos = object.find(needle);
    if (key_pos == std::string_view::npos) {
        *out = std::nullopt;
        return true;
    }
    auto pos = object.find(':', key_pos + needle.size());
    if (pos == std::string_view::npos) {
        return false;
    }
    ++pos;
    while (pos < object.size() && (object[pos] == ' ' || object[pos] == '\t')) {
        ++pos;
    }
    if (pos + 3 < object.size() && object.substr(pos, 4) == "null") {
        *out = std::nullopt;
        return true;
    }
    unsigned long long value = 0;
    const auto* begin = object.data() + pos;
    const auto* end = object.data() + object.size();
    const auto [ptr, ec] = std::from_chars(begin, end, value);
    if (ec != std::errc{}) {
        return false;
    }
    *out = static_cast<uint32_t>(value);
    return true;
}

bool ExtractObjectField(std::string_view object, std::string_view key, std::string* out)
{
    const std::string needle = "\"" + std::string(key) + "\"";
    const auto key_pos = object.find(needle);
    if (key_pos == std::string_view::npos) {
        return false;
    }
    auto pos = object.find(':', key_pos + needle.size());
    if (pos == std::string_view::npos) {
        return false;
    }
    ++pos;
    while (pos < object.size() && (object[pos] == ' ' || object[pos] == '\t')) {
        ++pos;
    }
    if (pos >= object.size() || object[pos] != '{') {
        return false;
    }
    int depth = 0;
    const auto start = pos;
    for (; pos < object.size(); ++pos) {
        const char ch = object[pos];
        if (ch == '{') {
            ++depth;
        }
        else if (ch == '}') {
            --depth;
            if (depth == 0) {
                *out = std::string(object.substr(start, pos - start + 1));
                return true;
            }
        }
        else if (ch == '"') {
            ++pos;
            while (pos < object.size()) {
                if (object[pos] == '\\') {
                    pos += 2;
                    continue;
                }
                if (object[pos] == '"') {
                    break;
                }
                ++pos;
            }
        }
    }
    return false;
}

} // namespace

std::string EscapeJsonString(std::string_view value)
{
    std::string out;
    out.reserve(value.size() + 8);
    for (const char ch : value) {
        switch (ch) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                out.push_back(ch);
                break;
        }
    }
    return out;
}

std::string UInt64ToDecimalString(uint64_t value)
{
    char buf[32];
    const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), value);
    if (ec != std::errc{}) {
        return "0";
    }
    return std::string(buf, ptr);
}

bool ParseUInt64Decimal(std::string_view text, uint64_t* out)
{
    if (!out) {
        return false;
    }
    text = Trim(text);
    unsigned long long value = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || ptr != text.data() + text.size()) {
        return false;
    }
    *out = static_cast<uint64_t>(value);
    return true;
}

std::string MakeRecordId(
    std::string_view stream_id,
    std::string_view capture_session_id,
    std::string_view sequence,
    std::string_view family,
    std::string_view record_type)
{
    std::string id;
    id.reserve(
        stream_id.size() + capture_session_id.size() + sequence.size() + family.size() + record_type.size() + 12);
    id.append(stream_id);
    id.push_back('|');
    id.append(capture_session_id);
    id.push_back('|');
    id.append(sequence);
    id.push_back('|');
    id.append(family);
    id.push_back('|');
    id.append(record_type);
    return id;
}

std::string SemanticPayloadForDedup(std::string_view payload_json)
{
    std::string out(payload_json);
    const std::string key = "\"observedAt\"";
    for (;;) {
        const auto key_pos = out.find(key);
        if (key_pos == std::string::npos) {
            break;
        }
        auto colon = out.find(':', key_pos + key.size());
        if (colon == std::string::npos) {
            break;
        }
        ++colon;
        while (colon < out.size() && (out[colon] == ' ' || out[colon] == '\t')) {
            ++colon;
        }
        if (colon >= out.size() || out[colon] != '"') {
            break;
        }
        ++colon;
        while (colon < out.size()) {
            if (out[colon] == '\\' && colon + 1 < out.size()) {
                colon += 2;
                continue;
            }
            if (out[colon] == '"') {
                ++colon;
                break;
            }
            ++colon;
        }
        auto erase_begin = key_pos;
        if (erase_begin > 0 && out[erase_begin - 1] == ',') {
            --erase_begin;
        }
        auto erase_end = colon;
        if (erase_begin == key_pos && erase_end < out.size() && out[erase_end] == ',') {
            ++erase_end;
        }
        out.erase(erase_begin, erase_end - erase_begin);
    }
    return out;
}

std::string EncodeRecordLine(const ArchiveRecord& record)
{
    std::ostringstream out;
    out << '{'
        << "\"formatVersion\":" << record.format_version << ','
        << "\"family\":\"" << EscapeJsonString(record.family) << "\","
        << "\"recordType\":\"" << EscapeJsonString(record.record_type) << "\","
        << "\"payloadVersion\":" << record.payload_version << ','
        << "\"recordId\":\"" << EscapeJsonString(record.record_id) << "\","
        << "\"captureSessionId\":\"" << EscapeJsonString(record.capture_session_id) << "\","
        << "\"streamId\":\"" << EscapeJsonString(record.stream_id) << "\","
        << "\"sequence\":\"" << EscapeJsonString(record.sequence) << "\","
        << "\"accountUuid\":\"" << EscapeJsonString(record.account_uuid) << "\","
        << "\"characterUuid\":\"" << EscapeJsonString(record.character_uuid) << "\","
        << "\"observedAt\":\"" << EscapeJsonString(record.observed_at) << "\","
        << "\"source\":\"" << EscapeJsonString(record.source) << "\","
        << "\"confidence\":\"" << EscapeJsonString(record.confidence) << "\",";
    if (record.map_id) {
        out << "\"mapId\":" << *record.map_id << ',';
    }
    else {
        out << "\"mapId\":null,";
    }
    out << "\"continent\":\"" << EscapeJsonString(record.continent) << "\","
        << "\"availability\":\"" << EscapeJsonString(record.availability) << "\","
        << "\"payload\":" << (record.payload_json.empty() ? "{}" : record.payload_json)
        << '}';
    return out.str();
}

std::optional<ArchiveRecord> DecodeRecordLine(std::string_view line)
{
    line = Trim(line);
    if (line.empty() || line.front() != '{' || line.back() != '}') {
        return std::nullopt;
    }
    ArchiveRecord record;
    if (!ExtractIntField(line, "formatVersion", &record.format_version)
        || !ExtractStringField(line, "family", &record.family)
        || !ExtractStringField(line, "recordType", &record.record_type)
        || !ExtractIntField(line, "payloadVersion", &record.payload_version)
        || !ExtractStringField(line, "recordId", &record.record_id)
        || !ExtractStringField(line, "captureSessionId", &record.capture_session_id)
        || !ExtractStringField(line, "streamId", &record.stream_id)
        || !ExtractStringField(line, "sequence", &record.sequence)
        || !ExtractStringField(line, "accountUuid", &record.account_uuid)
        || !ExtractStringField(line, "characterUuid", &record.character_uuid)
        || !ExtractStringField(line, "observedAt", &record.observed_at)
        || !ExtractStringField(line, "source", &record.source)
        || !ExtractStringField(line, "confidence", &record.confidence)
        || !ExtractOptionalUIntField(line, "mapId", &record.map_id)
        || !ExtractStringField(line, "continent", &record.continent)
        || !ExtractStringField(line, "availability", &record.availability)
        || !ExtractObjectField(line, "payload", &record.payload_json)) {
        return std::nullopt;
    }
    if (record.format_version != kArchiveFormatVersion) {
        return std::nullopt;
    }
    return record;
}

SegmentDecodeResult DecodeSegmentText(std::string_view utf8)
{
    SegmentDecodeResult result;
    size_t begin = 0;
    while (begin < utf8.size()) {
        const auto end = utf8.find('\n', begin);
        const auto line = end == std::string_view::npos ? utf8.substr(begin) : utf8.substr(begin, end - begin);
        if (end == std::string_view::npos) {
            if (!Trim(line).empty()) {
                result.truncated_tail = true;
            }
            break;
        }
        const auto trimmed = Trim(line);
        if (trimmed.empty()) {
            begin = end + 1;
            continue;
        }
        int format_version = 0;
        if (ExtractIntField(trimmed, "formatVersion", &format_version)
            && format_version != kArchiveFormatVersion) {
            result.incompatible_format = true;
            begin = end + 1;
            continue;
        }
        if (const auto decoded = DecodeRecordLine(trimmed)) {
            result.records.push_back(*decoded);
        }
        else {
            result.corrupt_middle = true;
            ++result.corrupt_line_count;
        }
        begin = end + 1;
    }
    return result;
}

std::string EncodeManifestJson(const ArchiveExportManifest& manifest)
{
    std::ostringstream out;
    out << '{'
        << "\"formatId\":\"" << EscapeJsonString(manifest.format_id) << "\","
        << "\"formatVersion\":" << manifest.format_version << ','
        << "\"createdAt\":\"" << EscapeJsonString(manifest.created_at_utc) << "\","
        << "\"exportUuid\":\"" << EscapeJsonString(manifest.export_uuid) << "\","
        << "\"accountUuid\":\"" << EscapeJsonString(manifest.account_uuid) << "\","
        << "\"characterUuid\":\"" << EscapeJsonString(manifest.character_uuid) << "\","
        << "\"sequenceFrom\":\"" << UInt64ToDecimalString(manifest.sequence_from) << "\","
        << "\"sequenceTo\":\"" << UInt64ToDecimalString(manifest.sequence_to) << "\","
        << "\"durableWatermark\":\"" << EscapeJsonString(manifest.durable_watermark) << "\","
        << "\"coverageNotes\":\"" << EscapeJsonString(manifest.coverage_notes) << "\","
        << "\"files\":[";
    for (size_t i = 0; i < manifest.files.size(); ++i) {
        const auto& file = manifest.files[i];
        if (i) {
            out << ',';
        }
        out << '{'
            << "\"path\":\"" << EscapeJsonString(file.relative_path) << "\","
            << "\"sizeBytes\":" << file.size_bytes << ','
            << "\"sha256\":\"" << EscapeJsonString(file.sha256_hex) << "\","
            << "\"missingOrCorrupt\":" << (file.missing_or_corrupt ? "true" : "false")
            << '}';
    }
    out << "]}";
    return out.str();
}

std::string EncodeCoverageJson(std::string_view notes, std::string_view status)
{
    std::ostringstream out;
    out << '{'
        << "\"formatId\":\"" << EscapeJsonString(kArchiveFormatId) << "\","
        << "\"formatVersion\":" << kArchiveFormatVersion << ','
        << "\"dataCaptureReady\":\"" << EscapeJsonString(status) << "\","
        << "\"notes\":\"" << EscapeJsonString(notes) << "\""
        << '}';
    return out.str();
}

}

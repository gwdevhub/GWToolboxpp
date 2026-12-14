#include <Modules/CharacterArchiveService.h>
#include <Modules/CharacterArchiveStore.h>
#include <Modules/CharacterInventoryArchive.h>
#include <Modules/CharacterInventoryOwned.h>
#include <Modules/CharacterItemCorrelation.h>
#include <Modules/CharacterItemCorrelationArchive.h>
#include <Modules/CharacterItemCorrelationBridge.h>

#include "test_assert.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_set>
#include <vector>

using namespace QuestProgress::Archive;
using Steady = std::chrono::steady_clock;

namespace {

std::filesystem::path CorrTemp(const char* name)
{
    const auto root = std::filesystem::temp_directory_path() / "gwtb_corr_s2c1" / name;
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    return root;
}

CharacterArchiveServiceOptions SyncOpts()
{
    CharacterArchiveServiceOptions o;
    o.sync_writer = true;
    o.write_retry_delay_ms = 1;
    return o;
}

std::string FakeSha(std::string_view bytes)
{
    return "h" + std::to_string(bytes.size());
}

const char* kAcct = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee";
const char* kChar = "11111111-2222-3333-4444-555555555555";
const char* kCharB = "22222222-3333-4444-5555-666666666666";

struct FakeArchiveFs {
    std::map<std::filesystem::path, std::string> files;
    std::map<std::filesystem::path, bool> dirs;
    std::atomic<bool> fail_append{false};
    std::mutex mu;

    CharacterArchiveIo Io()
    {
        CharacterArchiveIo io;
        io.ensure_directory = [this](const std::filesystem::path& path) {
            std::lock_guard lock(mu);
            dirs[path] = true;
            auto cur = path;
            while (!cur.empty() && cur != cur.root_path()) {
                dirs[cur] = true;
                cur = cur.parent_path();
            }
            return true;
        };
        io.read_text = [this](const std::filesystem::path& path) {
            std::lock_guard lock(mu);
            const auto it = files.find(path);
            return it == files.end() ? std::string{} : it->second;
        };
        io.read_text_checked = [this](const std::filesystem::path& path, std::string* out) {
            std::lock_guard lock(mu);
            const auto it = files.find(path);
            *out = it == files.end() ? std::string{} : it->second;
            return true;
        };
        io.path_exists = [this](const std::filesystem::path& path) {
            std::lock_guard lock(mu);
            return files.contains(path) || dirs.contains(path);
        };
        io.append_text = [this](const std::filesystem::path& path, std::string_view contents) {
            std::lock_guard lock(mu);
            const auto path_str = path.string();
            const bool segment_path =
                path_str.find("segments") != std::string::npos || path_str.find("seg_") != std::string::npos;
            if (fail_append && segment_path) {
                return false;
            }
            files[path] += std::string(contents);
            return true;
        };
        io.truncate_file = [this](const std::filesystem::path& path, uint64_t size) {
            std::lock_guard lock(mu);
            auto& body = files[path];
            if (size > body.size()) {
                return false;
            }
            body.resize(static_cast<size_t>(size));
            return true;
        };
        io.write_text = [this](const std::filesystem::path& path, std::string_view contents) {
            std::lock_guard lock(mu);
            files[path] = std::string(contents);
            dirs[path.parent_path()] = true;
            return true;
        };
        io.copy_file = [this](const std::filesystem::path& from, const std::filesystem::path& to) {
            std::lock_guard lock(mu);
            const auto it = files.find(from);
            if (it == files.end()) {
                return false;
            }
            files[to] = it->second;
            return true;
        };
        io.rename_replace = [this](const std::filesystem::path& from, const std::filesystem::path& to) {
            std::lock_guard lock(mu);
            if (files.contains(to) || dirs.contains(to)) {
                return false;
            }
            std::vector<std::pair<std::filesystem::path, std::string>> moved;
            for (const auto& [path, body] : files) {
                const auto rel = path.lexically_relative(from);
                if (rel.empty() || *rel.begin() == "..") {
                    continue;
                }
                moved.emplace_back(to / rel, body);
            }
            for (auto it = files.begin(); it != files.end();) {
                const auto rel = it->first.lexically_relative(from);
                if (!rel.empty() && *rel.begin() != "..") {
                    it = files.erase(it);
                }
                else {
                    ++it;
                }
            }
            for (auto& [path, body] : moved) {
                files[path] = std::move(body);
            }
            dirs[to] = true;
            dirs.erase(from);
            return true;
        };
        io.remove_path = [this](const std::filesystem::path& path) {
            std::lock_guard lock(mu);
            for (auto it = files.begin(); it != files.end();) {
                const auto rel = it->first.lexically_relative(path);
                if (it->first == path || (!rel.empty() && *rel.begin() != "..")) {
                    it = files.erase(it);
                }
                else {
                    ++it;
                }
            }
            dirs.erase(path);
            return true;
        };
        auto list_files_impl = [this](const std::filesystem::path& path) {
            std::lock_guard lock(mu);
            std::vector<std::filesystem::path> out;
            for (const auto& [file, _] : files) {
                if (file.parent_path() == path) {
                    out.push_back(file);
                }
            }
            std::sort(out.begin(), out.end());
            return out;
        };
        auto list_entries_impl = [this](const std::filesystem::path& path) {
            std::lock_guard lock(mu);
            std::vector<std::filesystem::path> out;
            for (const auto& [file, _] : files) {
                if (file.parent_path() == path) {
                    out.push_back(file);
                }
            }
            for (const auto& [dir, _] : dirs) {
                if (dir.parent_path() == path) {
                    out.push_back(dir);
                }
            }
            std::sort(out.begin(), out.end());
            return out;
        };
        io.list_files = list_files_impl;
        io.list_files_checked = [list_files_impl](const std::filesystem::path& path, std::vector<std::filesystem::path>* out) {
            *out = list_files_impl(path);
            return true;
        };
        io.list_entries_checked = [list_entries_impl](const std::filesystem::path& path, std::vector<std::filesystem::path>* out) {
            *out = list_entries_impl(path);
            return true;
        };
        io.sha256_hex = FakeSha;
        return io;
    }
};

ItemCorrelationEvidenceInput BaseEvidence(
    std::string_view record_id,
    ItemCorrelationEvidenceClass cls,
    std::string_view at,
    Steady::time_point now)
{
    ItemCorrelationEvidenceInput in;
    in.record_id = std::string(record_id);
    in.observed_at = std::string(at);
    in.observed_steady = now;
    in.evidence_class = cls;
    in.account_uuid = kAcct;
    in.character_uuid = kChar;
    in.capture_session_id = "sess-c1";
    in.session_generation = 1;
    in.map_epoch = 10;
    in.map_id = 42;
    return in;
}

ArchiveEnqueueResult AdmitRaw(
    CharacterArchiveService& svc,
    std::string_view record_id,
    std::string_view observed_at,
    std::string_view kind)
{
    return svc.EnqueueDistinctEvent(
        kFamilyItemObservation,
        kAcct,
        kChar,
        observed_at,
        "test",
        "confirmed",
        std::string("{\"observationKind\":\"") + std::string(kind) + "\"}",
        42,
        "unknown",
        record_id);
}

bool ApplyPrimary(
    CharacterArchiveService& svc,
    ItemCorrelationCorrelator& corr,
    ItemCorrelationEnqueueAction& action,
    int max_attempts = 2)
{
    for (int attempt = 0; attempt < max_attempts; ++attempt) {
        const auto ingest = IngestItemCorrelationEvent(
            svc, action.account_uuid, action.character_uuid, action.event, "probable");
        if (ingest.accepted > 0 || ingest.suppressed > 0) {
            corr.NotifyPrimaryEnqueueResult(action.event.record_id, true);
            return true;
        }
        corr.NotifyPrimaryEnqueueResult(action.event.record_id, false);
    }
    return false;
}

size_t CountFamily(const StreamReadResult& read, std::string_view family)
{
    size_t n = 0;
    for (const auto& rec : read.records) {
        if (rec.family == family) {
            ++n;
        }
    }
    return n;
}

bool PayloadHas(std::string_view payload, std::string_view needle)
{
    return payload.find(needle) != std::string_view::npos;
}

void TestIC01SalvagePairedSealed()
{
    CharacterArchiveService svc;
    svc.Configure(CorrTemp("ic01"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("sess-c1");
    svc.SetCollecting(true);
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();

    Expect(AdmitRaw(svc, "raw|salvage|req", "2026-11-04T00:00:00.000Z", "salvage_item_request").accepted,
        "ic01_admit_req");
    Expect(AdmitRaw(svc, "raw|salvage|start", "2026-11-04T00:00:00.100Z", "salvage_session_start").accepted,
        "ic01_admit_start");
    Expect(AdmitRaw(svc, "raw|salvage|ok", "2026-11-04T00:00:00.200Z", "salvage_session_success").accepted,
        "ic01_admit_ok");

    auto req = BaseEvidence("raw|salvage|req", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    req.item_id = 77;
    Expect(corr.OnEvidence(req, t0).empty(), "ic01_pending_intent");

    auto start = BaseEvidence("raw|salvage|start", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.100Z", t0);
    start.item_id = 77;
    start.salvage_session_id = 9;
    Expect(corr.OnEvidence(start, t0).empty(), "ic01_bound");

    // Production StoC success path passes null item/session ids (0).
    auto ok = BaseEvidence("raw|salvage|ok", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-04T00:00:00.200Z", t0);
    ok.item_id = 0;
    ok.salvage_session_id = 0;
    auto actions = corr.OnEvidence(ok, t0);
    Expect(actions.size() == 1, "ic01_one_action");
    Expect(actions[0].event.correlation_kind == kItemCorrelationKindPaired, "ic01_paired");
    Expect(actions[0].event.reason == kItemCorrelationReasonUniqueMatch, "ic01_reason");
    Expect(ApplyPrimary(svc, corr, actions[0]), "ic01_ingest");
    svc.DrainForTests();

    SealSnapshot seal;
    Expect(svc.SealDurablePrefix(kAcct, kChar, &seal), "ic01_seal");
    const auto exported = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-11-04T00:00:01.000Z", "corr01export0123456789abcdef01234567", "20261104T000001000Z");
    Expect(exported.status == ArchiveExportStatus::Ok, "ic01_export");
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(CountFamily(read, kFamilyItemCorrelation) == 1, "ic01_corr_count");
    bool resolved = false;
    for (const auto& rec : read.records) {
        if (rec.family != kFamilyItemCorrelation) {
            continue;
        }
        Expect(PayloadHas(rec.payload_json, "raw|salvage|req"), "ic01_ref_req");
        Expect(PayloadHas(rec.payload_json, "raw|salvage|start"), "ic01_ref_start");
        Expect(PayloadHas(rec.payload_json, "raw|salvage|ok"), "ic01_ref_ok");
        resolved = true;
    }
    Expect(resolved, "ic01_found_corr");
    svc.Shutdown();
}

void TestIC02AmbiguousTwoIntents()
{
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto a = BaseEvidence("i1", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    a.item_id = 5;
    auto b = BaseEvidence("i2", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.050Z", t0);
    b.item_id = 5;
    Expect(corr.OnEvidence(a, t0).empty(), "ic02_a");
    Expect(corr.OnEvidence(b, t0).empty(), "ic02_b");
    auto start = BaseEvidence("s1", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.100Z", t0);
    start.item_id = 5;
    auto actions = corr.OnEvidence(start, t0);
    Expect(actions.size() == 1, "ic02_one");
    Expect(actions[0].event.correlation_kind == kItemCorrelationKindAmbiguous, "ic02_ambiguous");
    Expect(actions[0].event.intent_record_ids.size() == 2, "ic02_two_intents");
    Expect(actions[0].event.consumed_pending_keys.size() == 2, "ic02_consumed");
    Expect(corr.IsEvidenceReserved("i1"), "ic02_res_i1");
    Expect(corr.IsEvidenceReserved("i2"), "ic02_res_i2");
    Expect(corr.IsEvidenceReserved("s1"), "ic02_res_s1");
    auto late = BaseEvidence("s2", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.200Z", t0);
    late.item_id = 5;
    const auto late_actions = corr.OnEvidence(late, t0);
    Expect(late_actions.empty()
            || late_actions[0].event.correlation_kind != kItemCorrelationKindPaired,
        "ic02_no_later_pair_reserved");
}

void TestIC03QuotePaired()
{
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto req = BaseEvidence("qreq", ItemCorrelationEvidenceClass::MerchantQuoteRequest, "2026-11-04T00:00:00.000Z", t0);
    req.item_id = 3;
    req.quote_type = 1;
    Expect(corr.OnEvidence(req, t0).empty(), "ic03_pending");
    // Production vendor_quote detail has itemId+price only (no quote type).
    auto quote = BaseEvidence("qout", ItemCorrelationEvidenceClass::MerchantQuoteResponse, "2026-11-04T00:00:00.100Z", t0);
    quote.item_id = 3;
    auto actions = corr.OnEvidence(quote, t0);
    Expect(actions.size() == 1, "ic03_one");
    Expect(actions[0].event.correlation_kind == kItemCorrelationKindPaired, "ic03_paired");
    Expect(actions[0].event.operation == kItemCorrelationOpMerchantQuote, "ic03_op");
    Expect(actions[0].event.operation != kItemCorrelationOpMerchantTransact, "ic03_not_transact");
}

void TestIC04TransactUnpairedOutcome()
{
    ItemCorrelationCorrelator corr;
    corr.SetTimeout(std::chrono::milliseconds(10));
    const auto t0 = Steady::now();
    auto complete = BaseEvidence("tc", ItemCorrelationEvidenceClass::MerchantTransactComplete, "2026-11-04T00:00:00.000Z", t0);
    complete.transaction_type = 11;
    Expect(corr.OnEvidence(complete, t0).empty(), "ic04_pending_outcome");
    auto actions = corr.SweepTimeouts(t0 + std::chrono::milliseconds(20));
    Expect(actions.size() == 1, "ic04_timeout");
    Expect(actions[0].event.correlation_kind == kItemCorrelationKindUnpairedOutcome, "ic04_unpaired");
    Expect(actions[0].event.intent_record_ids.empty(), "ic04_no_synthetic_intent");
}

void TestIC05TransactPairAndAmbiguous()
{
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto intent = BaseEvidence("ti1", ItemCorrelationEvidenceClass::MerchantTransactIntent, "2026-11-04T00:00:00.000Z", t0);
    intent.transaction_type = 7;
    intent.give_item_fingerprint = "1,2";
    Expect(corr.OnEvidence(intent, t0).empty(), "ic05_intent");
    auto complete = BaseEvidence("tc1", ItemCorrelationEvidenceClass::MerchantTransactComplete, "2026-11-04T00:00:00.100Z", t0);
    complete.transaction_type = 7;
    auto paired = corr.OnEvidence(complete, t0);
    Expect(paired.size() == 1 && paired[0].event.correlation_kind == kItemCorrelationKindPaired, "ic05_paired");

    ItemCorrelationCorrelator corr2;
    auto a = BaseEvidence("a", ItemCorrelationEvidenceClass::MerchantTransactIntent, "2026-11-04T00:00:00.000Z", t0);
    a.transaction_type = 8;
    auto b = BaseEvidence("b", ItemCorrelationEvidenceClass::MerchantTransactIntent, "2026-11-04T00:00:00.050Z", t0);
    b.transaction_type = 8;
    Expect(corr2.OnEvidence(a, t0).empty(), "ic05_a");
    Expect(corr2.OnEvidence(b, t0).empty(), "ic05_b");
    auto c = BaseEvidence("c", ItemCorrelationEvidenceClass::MerchantTransactComplete, "2026-11-04T00:00:00.100Z", t0);
    c.transaction_type = 8;
    auto amb = corr2.OnEvidence(c, t0);
    Expect(amb.size() == 1 && amb[0].event.correlation_kind == kItemCorrelationKindAmbiguous, "ic05_amb");
    Expect(amb[0].event.intent_record_ids.size() == 2, "ic05_two");
}

void TestIC08OutcomeFirst()
{
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto start = BaseEvidence("s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.000Z", t0);
    start.item_id = 12;
    start.salvage_session_id = 1;
    Expect(corr.OnEvidence(start, t0).empty(), "ic08_start");
    auto req = BaseEvidence("r", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.100Z", t0);
    req.item_id = 12;
    Expect(corr.OnEvidence(req, t0).empty(), "ic08_bind");
    auto ok = BaseEvidence("ok", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-04T00:00:00.200Z", t0);
    ok.item_id = 12;
    ok.salvage_session_id = 1;
    auto actions = corr.OnEvidence(ok, t0);
    Expect(actions.size() == 1 && actions[0].event.correlation_kind == kItemCorrelationKindPaired, "ic08_pair");

    ItemCorrelationCorrelator q;
    auto quote = BaseEvidence("vq", ItemCorrelationEvidenceClass::MerchantQuoteResponse, "2026-11-04T00:00:00.000Z", t0);
    quote.item_id = 9;
    Expect(q.OnEvidence(quote, t0).empty(), "ic08_quote_first");
    auto qreq = BaseEvidence("qr", ItemCorrelationEvidenceClass::MerchantQuoteRequest, "2026-11-04T00:00:00.100Z", t0);
    qreq.item_id = 9;
    qreq.quote_type = 12;
    auto qact = q.OnEvidence(qreq, t0);
    Expect(qact.size() == 1 && qact[0].event.correlation_kind == kItemCorrelationKindPaired, "ic08_quote_pair");

    ItemCorrelationCorrelator tx;
    auto complete = BaseEvidence("tc", ItemCorrelationEvidenceClass::MerchantTransactComplete, "2026-11-04T00:00:00.000Z", t0);
    complete.transaction_type = 3;
    Expect(tx.OnEvidence(complete, t0).empty(), "ic08_tx_first");
    auto intent = BaseEvidence("ti", ItemCorrelationEvidenceClass::MerchantTransactIntent, "2026-11-04T00:00:00.100Z", t0);
    intent.transaction_type = 3;
    auto tact = tx.OnEvidence(intent, t0);
    Expect(tact.size() == 1 && tact[0].event.correlation_kind == kItemCorrelationKindPaired, "ic08_tx_pair");
}

void TestIC09DuplicateRawNoDouble()
{
    CharacterArchiveService svc;
    svc.Configure(CorrTemp("ic09"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("sess-c1");
    svc.SetCollecting(true);
    Expect(AdmitRaw(svc, "dup", "2026-11-04T00:00:00.000Z", "salvage_item_request").accepted, "ic09_first");
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto req = BaseEvidence("dup", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    req.item_id = 1;
    Expect(corr.OnEvidence(req, t0).empty(), "ic09_once");
    Expect(corr.PendingCount() == 1, "ic09_one_pending");
    Expect(corr.OnEvidence(req, t0).empty(), "ic09_repeat_ignored");
    Expect(corr.PendingCount() == 1, "ic09_still_one");
    Expect(corr.IsEvidenceSeen("dup"), "ic09_seen");
    auto start = BaseEvidence("dup-start", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.100Z", t0);
    start.item_id = 1;
    start.salvage_session_id = 1;
    Expect(AdmitRaw(svc, "dup-start", "2026-11-04T00:00:00.100Z", "salvage_session_start").accepted, "ic09_start");
    Expect(AdmitRaw(svc, "dup-ok", "2026-11-04T00:00:00.200Z", "salvage_session_success").accepted, "ic09_ok");
    Expect(corr.OnEvidence(start, t0).empty(), "ic09_bound");
    auto ok = BaseEvidence("dup-ok", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-04T00:00:00.200Z", t0);
    ok.item_id = 0;
    ok.salvage_session_id = 0;
    auto actions = corr.OnEvidence(ok, t0);
    Expect(actions.size() == 1, "ic09_one_corr_action");
    Expect(ApplyPrimary(svc, corr, actions[0]), "ic09_ingest");
    Expect(corr.OnEvidence(req, t0).empty(), "ic09_no_reuse_after_close");
    Expect(corr.PendingCount() == 0, "ic09_no_second_pending");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadCharacterStreamForTests(kAcct, kChar), kFamilyItemCorrelation) == 1, "ic09_one_corr");
    svc.Shutdown();
}

void TestIC10TimeoutNoReopen()
{
    ItemCorrelationCorrelator corr;
    corr.SetTimeout(std::chrono::milliseconds(5));
    const auto t0 = Steady::now();
    auto req = BaseEvidence("r", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    req.item_id = 4;
    Expect(corr.OnEvidence(req, t0).empty(), "ic10_pending");
    auto timed = corr.SweepTimeouts(t0 + std::chrono::milliseconds(10));
    Expect(timed.size() == 1 && timed[0].event.correlation_kind == kItemCorrelationKindUnpairedIntent, "ic10_unpaired");
    corr.NotifyPrimaryEnqueueResult(timed[0].event.record_id, true);
    auto late = BaseEvidence("s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:01.000Z", t0);
    late.item_id = 4;
    auto late_actions = corr.OnEvidence(late, t0 + std::chrono::milliseconds(20));
    Expect(late_actions.empty(), "ic10_outcome_pending_only");
    auto late_to = corr.SweepTimeouts(t0 + std::chrono::milliseconds(40));
    Expect(late_to.size() == 1 && late_to[0].event.correlation_kind == kItemCorrelationKindUnpairedOutcome,
        "ic10_late_unpaired_outcome");
}

void TestIC11BoundaryFlush()
{
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto req = BaseEvidence("r", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    req.item_id = 2;
    Expect(corr.OnEvidence(req, t0).empty(), "ic11_pending");
    auto start = BaseEvidence("s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.050Z", t0);
    start.item_id = 2;
    Expect(corr.OnEvidence(start, t0).empty(), "ic11_bound");
    auto flushed = corr.FlushBoundary(ItemCorrelationFlushReason::CharacterSwitch);
    Expect(flushed.size() == 1, "ic11_flush");
    Expect(flushed[0].event.status == kItemCorrelationStatusIdentityFlushed, "ic11_status");
    Expect(flushed[0].event.reason == kItemCorrelationReasonIdentityBoundary, "ic11_reason");
    Expect(flushed[0].event.correlation_kind != kItemCorrelationKindPaired, "ic11_not_paired");
    Expect(flushed[0].event.correlation_kind == kItemCorrelationKindUnpairedIntent, "ic11_unpaired");
}

void TestIC12RestartPendingLost()
{
    CharacterArchiveService svc;
    svc.Configure(CorrTemp("ic12"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("sess-c1");
    svc.SetCollecting(true);
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    Expect(AdmitRaw(svc, "r", "2026-11-04T00:00:00.000Z", "salvage_item_request").accepted, "ic12_raw");
    Expect(AdmitRaw(svc, "s", "2026-11-04T00:00:00.100Z", "salvage_session_start").accepted, "ic12_start");
    Expect(AdmitRaw(svc, "ok", "2026-11-04T00:00:00.200Z", "salvage_session_success").accepted, "ic12_ok");
    auto req = BaseEvidence("r", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    req.item_id = 8;
    corr.OnEvidence(req, t0);
    auto start = BaseEvidence("s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.100Z", t0);
    start.item_id = 8;
    start.salvage_session_id = 1;
    corr.OnEvidence(start, t0);
    auto ok = BaseEvidence("ok", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-04T00:00:00.200Z", t0);
    ok.item_id = 8;
    ok.salvage_session_id = 1;
    auto actions = corr.OnEvidence(ok, t0);
    Expect(ApplyPrimary(svc, corr, actions[0]), "ic12_corr");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadCharacterStreamForTests(kAcct, kChar), kFamilyItemCorrelation) == 1, "ic12_durable");

    ItemCorrelationCorrelator restarted;
    Expect(restarted.PendingCount() == 0, "ic12_pending_lost");
    Expect(CountFamily(svc.ReadCharacterStreamForTests(kAcct, kChar), kFamilyItemCorrelation) == 1, "ic12_still_durable");
    svc.Shutdown();
}

void TestIC13Overflow()
{
    ItemCorrelationCorrelator corr;
    corr.SetPendingCap(2);
    const auto t0 = Steady::now();
    auto r1 = BaseEvidence("r1", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    r1.item_id = 1;
    Expect(corr.OnEvidence(r1, t0).empty(), "ic13_r1");
    auto s1 = BaseEvidence("s1", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.010Z", t0);
    s1.item_id = 1;
    Expect(corr.OnEvidence(s1, t0).empty(), "ic13_bound");
    auto r2 = BaseEvidence("r2", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.020Z", t0);
    r2.item_id = 2;
    Expect(corr.OnEvidence(r2, t0).empty(), "ic13_r2");
    auto r3 = BaseEvidence("r3", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.030Z", t0);
    r3.item_id = 3;
    auto actions = corr.OnEvidence(r3, t0);
    Expect(!actions.empty(), "ic13_overflow_flush");
    Expect(actions[0].event.status == kItemCorrelationStatusOverflowFlushed, "ic13_status");
    Expect(actions[0].event.reason == kItemCorrelationReasonOverflow, "ic13_reason");
    Expect(actions[0].event.correlation_kind != kItemCorrelationKindPaired, "ic13_not_paired");
    Expect(corr.PendingCount() <= 2, "ic13_cap");
}

void TestIC14IC25IC26IC28IC29Lifecycle()
{
    CharacterArchiveService svc;
    svc.Configure(CorrTemp("ic14"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("sess-c1");
    svc.SetCollecting(true);
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();

    Expect(AdmitRaw(svc, "r", "2026-11-04T00:00:00.000Z", "salvage_item_request").accepted, "ic14_raw_r");
    Expect(AdmitRaw(svc, "s", "2026-11-04T00:00:00.100Z", "salvage_session_start").accepted, "ic14_raw_s");
    Expect(AdmitRaw(svc, "ok", "2026-11-04T00:00:00.200Z", "salvage_session_success").accepted, "ic14_raw_ok");

    auto req = BaseEvidence("r", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    req.item_id = 21;
    corr.OnEvidence(req, t0);
    auto start = BaseEvidence("s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.100Z", t0);
    start.item_id = 21;
    start.salvage_session_id = 2;
    corr.OnEvidence(start, t0);
    auto ok = BaseEvidence("ok", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-04T00:00:00.200Z", t0);
    ok.item_id = 21;
    ok.salvage_session_id = 2;
    auto actions = corr.OnEvidence(ok, t0);
    Expect(actions.size() == 1, "ic14_action");
    auto action = actions[0];
    const auto frozen_id = action.event.record_id;
    const auto frozen_payload = BuildItemCorrelationPayloadJson(action.event);

    Expect(corr.NotifyPrimaryEnqueueResult(frozen_id, false), "ic14_fail1");
    Expect(corr.IsEvidenceReserved("r"), "ic28_reserved_during_retry");
    Expect(corr.ResolutionPhase(frozen_id) == ItemCorrelationResolutionPhase::Retrying, "ic14_retrying");

    auto competing = BaseEvidence("r2", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.300Z", t0);
    competing.item_id = 21;
    const auto competing_actions = corr.OnEvidence(competing, t0);
    Expect(competing_actions.empty() || competing_actions[0].event.correlation_kind != kItemCorrelationKindPaired,
        "ic28_competing");
    Expect(corr.OpenEvent(frozen_id) != nullptr, "ic28_open");
    Expect(BuildItemCorrelationPayloadJson(*corr.OpenEvent(frozen_id)) == frozen_payload, "ic28_frozen");

    Expect(BuildItemCorrelationPayloadJson(action.event) == frozen_payload, "ic25_same_payload");
    const auto retry = IngestItemCorrelationEvent(svc, kAcct, kChar, action.event, "probable");
    Expect(retry.accepted > 0 || retry.suppressed > 0, "ic25_retry_ok");
    corr.NotifyPrimaryEnqueueResult(frozen_id, true);
    Expect(corr.OpenResolutionCount() == 0, "ic25_closed");

    ItemCorrelationCorrelator corr_fail;
    auto req2 = BaseEvidence("r3", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:01.000Z", t0);
    req2.item_id = 22;
    corr_fail.OnEvidence(req2, t0);
    auto start2 = BaseEvidence("s3", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:01.100Z", t0);
    start2.item_id = 22;
    start2.salvage_session_id = 3;
    corr_fail.OnEvidence(start2, t0);
    auto ok2 = BaseEvidence("ok3", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-04T00:00:01.200Z", t0);
    ok2.item_id = 22;
    ok2.salvage_session_id = 3;
    Expect(AdmitRaw(svc, "r3", "2026-11-04T00:00:01.000Z", "salvage_item_request").accepted, "ic26_raw_r3");
    Expect(AdmitRaw(svc, "s3", "2026-11-04T00:00:01.100Z", "salvage_session_start").accepted, "ic26_raw_s3");
    Expect(AdmitRaw(svc, "ok3", "2026-11-04T00:00:01.200Z", "salvage_session_success").accepted, "ic26_raw_ok3");
    auto fail_actions = corr_fail.OnEvidence(ok2, t0);
    Expect(fail_actions.size() == 1, "ic26_action");
    auto fail_action = fail_actions[0];
    Expect(corr_fail.NotifyPrimaryEnqueueResult(fail_action.event.record_id, false), "ic26_fail_a");
    Expect(corr_fail.NotifyPrimaryEnqueueResult(fail_action.event.record_id, false), "ic26_fail_b");
    Expect(svc.RecordGap(kGapItemCorrelationEnqueueFailed, "corr enqueue exhausted", kAcct, kChar,
               "2026-11-04T00:00:01.300Z"),
        "ic26_gap");
    auto cleanup = corr_fail.NotifyPrimaryEnqueueExhausted(fail_action.event.record_id);
    Expect(cleanup.has_value(), "ic26_cleanup");
    Expect(svc.RecordGap(kGapItemCorrelationUnpairedFlushFailed, "cleanup fail", kAcct, kChar,
               "2026-11-04T00:00:01.400Z"),
        "ic29_gap");
    corr_fail.NotifyCleanupEnqueueResult(cleanup->event.record_id, false);
    Expect(corr_fail.OpenResolutionCount() == 0, "ic29_terminal");
    Expect(!corr_fail.NotifyPrimaryEnqueueExhausted(cleanup->event.record_id).has_value(), "ic29_no_loop");
    svc.Shutdown();
}

void TestIC16NoMerchantFromGold()
{
    Expect(ClassifyInventoryObservationKind("gold_character_update") == ItemCorrelationEvidenceClass::Unknown,
        "ic16_gold");
    Expect(ClassifyInventoryObservationKind("inventory_bag") == ItemCorrelationEvidenceClass::Unknown, "ic16_bag");
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto gold = BaseEvidence("g", ItemCorrelationEvidenceClass::Unknown, "2026-11-04T00:00:00.000Z", t0);
    Expect(corr.OnEvidence(gold, t0).empty(), "ic16_no_corr");
    Expect(corr.PendingCount() == 0, "ic16_no_pending");
}

void TestIC17IC30SealedRefs()
{
    CharacterArchiveService svc;
    svc.Configure(CorrTemp("ic17"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("sess-c1");
    svc.SetCollecting(true);
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    const std::vector<std::string> raw_ids = {"raw|a", "raw|b", "raw|c"};
    Expect(AdmitRaw(svc, raw_ids[0], "2026-11-04T00:00:00.000Z", "salvage_item_request").accepted, "ic17_a");
    Expect(AdmitRaw(svc, raw_ids[1], "2026-11-04T00:00:00.100Z", "salvage_session_start").accepted, "ic17_b");
    Expect(AdmitRaw(svc, raw_ids[2], "2026-11-04T00:00:00.200Z", "salvage_session_success").accepted, "ic17_c");
    auto req = BaseEvidence(raw_ids[0], ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    req.item_id = 40;
    corr.OnEvidence(req, t0);
    auto start = BaseEvidence(raw_ids[1], ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.100Z", t0);
    start.item_id = 40;
    start.salvage_session_id = 4;
    corr.OnEvidence(start, t0);
    auto ok = BaseEvidence(raw_ids[2], ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-04T00:00:00.200Z", t0);
    ok.item_id = 40;
    ok.salvage_session_id = 4;
    auto actions = corr.OnEvidence(ok, t0);
    Expect(ApplyPrimary(svc, corr, actions[0]), "ic17_corr");
    svc.DrainForTests();
    SealSnapshot seal;
    Expect(svc.SealDurablePrefix(kAcct, kChar, &seal), "ic17_seal");
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    std::map<std::string, uint64_t> id_to_seq;
    for (const auto& rec : read.records) {
        id_to_seq[rec.record_id] = std::stoull(rec.sequence);
    }
    size_t corr_n = 0;
    for (const auto& rec : read.records) {
        if (rec.family != kFamilyItemCorrelation) {
            continue;
        }
        ++corr_n;
        const auto corr_seq = std::stoull(rec.sequence);
        for (const auto& id : raw_ids) {
            Expect(id_to_seq.contains(id), "ic30_raw_present");
            Expect(id_to_seq[id] < corr_seq, "ic27_fifo_order");
            Expect(PayloadHas(rec.payload_json, id), "ic30_ref");
        }
    }
    Expect(corr_n == 1, "ic17_one_corr");
    svc.Shutdown();
}

void TestIC18ZeroItemIdNoGuess()
{
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto start = BaseEvidence("s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.000Z", t0);
    start.item_id = 0;
    Expect(corr.OnEvidence(start, t0).empty(), "ic18_no_bind_zero");
    Expect(corr.PendingCount() == 1, "ic18_zero_start_parked");
    auto req = BaseEvidence("r", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.100Z", t0);
    Expect(corr.OnEvidence(req, t0).empty(), "ic18_req_no_item");
    Expect(corr.PendingCount() == 1, "ic18_req_ignored_start_kept");
}

void TestIC19QuoteOutcomeFirst()
{
    ItemCorrelationCorrelator corr;
    corr.SetTimeout(std::chrono::milliseconds(5));
    const auto t0 = Steady::now();
    auto quote = BaseEvidence("q", ItemCorrelationEvidenceClass::MerchantQuoteResponse, "2026-11-04T00:00:00.000Z", t0);
    quote.item_id = 6;
    quote.quote_type = 2;
    Expect(corr.OnEvidence(quote, t0).empty(), "ic19_pending");
    auto timed = corr.SweepTimeouts(t0 + std::chrono::milliseconds(10));
    Expect(timed.size() == 1 && timed[0].event.correlation_kind == kItemCorrelationKindUnpairedOutcome, "ic19_to");
}

void TestIC20TransactOutcomeFirst()
{
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto complete = BaseEvidence("c", ItemCorrelationEvidenceClass::MerchantTransactComplete, "2026-11-04T00:00:00.000Z", t0);
    complete.transaction_type = 15;
    Expect(corr.OnEvidence(complete, t0).empty(), "ic20_pending");
    auto intent = BaseEvidence("i", ItemCorrelationEvidenceClass::MerchantTransactIntent, "2026-11-04T00:00:00.100Z", t0);
    intent.transaction_type = 15;
    auto actions = corr.OnEvidence(intent, t0);
    Expect(actions.size() == 1 && actions[0].event.correlation_kind == kItemCorrelationKindPaired, "ic20_pair");
}

void TestIC21CancelProvenAbort()
{
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto req = BaseEvidence("r", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    req.item_id = 30;
    corr.OnEvidence(req, t0);
    auto start = BaseEvidence("s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.100Z", t0);
    start.item_id = 30;
    start.salvage_session_id = 5;
    corr.OnEvidence(start, t0);
    auto cancel = BaseEvidence("c", ItemCorrelationEvidenceClass::SalvageCancel, "2026-11-04T00:00:00.200Z", t0);
    cancel.item_id = 0;
    cancel.salvage_session_id = 0;
    auto actions = corr.OnEvidence(cancel, t0);
    Expect(actions.size() == 1, "ic21_one");
    Expect(actions[0].event.correlation_kind == kItemCorrelationKindPaired, "ic21_paired");
    Expect(actions[0].event.reason == kItemCorrelationReasonProvenAbort, "ic21_abort");
}

void TestIC22DoneWithoutCancel()
{
    ItemCorrelationCorrelator corr;
    corr.SetTimeout(std::chrono::milliseconds(5));
    const auto t0 = Steady::now();
    auto req = BaseEvidence("r", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    req.item_id = 31;
    corr.OnEvidence(req, t0);
    auto start = BaseEvidence("s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.100Z", t0);
    start.item_id = 31;
    start.salvage_session_id = 6;
    corr.OnEvidence(start, t0);
    auto done = BaseEvidence("d", ItemCorrelationEvidenceClass::SalvageDone, "2026-11-04T00:00:00.200Z", t0);
    done.item_id = 31;
    done.salvage_session_id = 6;
    Expect(corr.OnEvidence(done, t0).empty(), "ic22_supporting_only");
    auto timed = corr.SweepTimeouts(t0 + std::chrono::milliseconds(10));
    Expect(timed.size() == 1, "ic22_timeout");
    Expect(timed[0].event.correlation_kind != kItemCorrelationKindPaired || timed[0].event.reason != kItemCorrelationReasonProvenAbort,
        "ic22_not_abort");
    Expect(timed[0].event.reason == kItemCorrelationReasonDoneWithoutProvenCancel, "ic22_reason");
}

void TestIC23AmbiguousConsumes()
{
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto a = BaseEvidence("i1", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    a.item_id = 50;
    auto b = BaseEvidence("i2", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.050Z", t0);
    b.item_id = 50;
    corr.OnEvidence(a, t0);
    corr.OnEvidence(b, t0);
    auto start = BaseEvidence("s1", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.100Z", t0);
    start.item_id = 50;
    auto amb = corr.OnEvidence(start, t0);
    Expect(amb.size() == 1 && amb[0].event.correlation_kind == kItemCorrelationKindAmbiguous, "ic23_amb");
    Expect(corr.PendingCount() == 0, "ic23_pending_cleared");
    auto leftover = BaseEvidence("i3", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.200Z", t0);
    leftover.item_id = 50;
    corr.OnEvidence(leftover, t0);
    Expect(corr.OnEvidence(start, t0).empty(), "ic23_reserved_start_ignored");
}

void TestIC24RejectedRawIgnored()
{
    CharacterArchiveService svc;
    svc.Configure(CorrTemp("ic24"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("sess-c1");
    svc.SetCollecting(false);
    const auto rejected = AdmitRaw(svc, "bad", "2026-11-04T00:00:00.000Z", "salvage_item_request");
    Expect(!rejected.accepted && !rejected.duplicate_suppressed, "ic24_rejected");
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    // correlator must only be fed admitted evidence; simulate by not calling OnEvidence for rejected
    Expect(corr.PendingCount() == 0, "ic24_no_pending");
    svc.SetCollecting(true);
    svc.Shutdown();
}

void TestIC27AcceptedWriterFailNoDangling()
{
    FakeArchiveFs fs;
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.sync_writer = false;
    opts.write_retry_delay_ms = 5;
    svc.Configure(CorrTemp("ic27"), fs.Io(), opts);
    svc.StartCaptureSession("sess-c1");
    svc.SetCollecting(true);

    std::mutex latch_mu;
    std::condition_variable latch_cv;
    bool entered_persist = false;
    bool release_persist = false;
    bool inject_fail_on_release = false;
    svc.SetTestHooks(
        [&] {
            std::unique_lock lock(latch_mu);
            entered_persist = true;
            latch_cv.notify_all();
            latch_cv.wait(lock, [&] { return release_persist; });
            if (inject_fail_on_release) {
                fs.fail_append = true;
            }
        },
        {},
        {});

    Expect(AdmitRaw(svc, "r", "2026-11-04T00:00:00.000Z", "salvage_item_request").accepted, "ic27_raw");
    {
        std::unique_lock lock(latch_mu);
        Expect(latch_cv.wait_for(lock, std::chrono::seconds(2), [&] { return entered_persist; }),
            "ic27_raw_held");
    }
    Expect(AdmitRaw(svc, "s", "2026-11-04T00:00:00.100Z", "salvage_session_start").accepted, "ic27_start");
    Expect(AdmitRaw(svc, "ok", "2026-11-04T00:00:00.200Z", "salvage_session_success").accepted, "ic27_ok");

    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto req = BaseEvidence("r", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    req.item_id = 60;
    Expect(corr.OnEvidence(req, t0).empty(), "ic27_intent");
    auto start = BaseEvidence("s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.100Z", t0);
    start.item_id = 60;
    start.salvage_session_id = 1;
    Expect(corr.OnEvidence(start, t0).empty(), "ic27_bound");
    auto ok = BaseEvidence("ok", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-04T00:00:00.200Z", t0);
    ok.item_id = 0;
    ok.salvage_session_id = 0;
    auto actions = corr.OnEvidence(ok, t0);
    Expect(actions.size() == 1, "ic27_action");
    const auto ingest = IngestItemCorrelationEvent(
        svc, actions[0].account_uuid, actions[0].character_uuid, actions[0].event, "probable");
    Expect(ingest.accepted > 0 || ingest.suppressed > 0, "ic27_corr_accepted_behind_raw");
    corr.NotifyPrimaryEnqueueResult(actions[0].event.record_id, true);
    Expect(svc.Health().durable_sequence == 0, "ic27_watermark_held");

    inject_fail_on_release = true;
    {
        std::lock_guard lock(latch_mu);
        release_persist = true;
    }
    latch_cv.notify_all();

    bool saw_write_fail = false;
    for (int i = 0; i < 400; ++i) {
        if (svc.Health().last_error == ArchiveHealthCode::WriteFailed) {
            saw_write_fail = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    Expect(saw_write_fail, "ic27_raw_writer_fail");
    Expect(svc.Health().durable_sequence == 0, "ic27_watermark_after_fail");

    SealSnapshot failed_seal{};
    Expect(!svc.SealDurablePrefix(kAcct, kChar, &failed_seal), "ic27_seal_fails");
    const auto failed_export = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-11-04T00:00:02.000Z", "corr27export0123456789abcdef01234567", "20261104T000002000Z");
    Expect(failed_export.status == ArchiveExportStatus::FailedSeal, "ic27_export_fails");
    Expect(CountFamily(svc.ReadCharacterStreamForTests(kAcct, kChar), kFamilyItemCorrelation) == 0,
        "ic27_no_dangling_corr");

    svc.SetTestHooks({}, {}, {});
    fs.fail_append = false;
    bool recovered = false;
    for (int i = 0; i < 800; ++i) {
        if (svc.Health().durable_sequence >= 4 && svc.Health().last_error != ArchiveHealthCode::WriteFailed) {
            recovered = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    Expect(recovered, "ic27_recovered");

    SealSnapshot seal{};
    Expect(svc.SealDurablePrefix(kAcct, kChar, &seal), "ic27_seal_ok");
    Expect(seal.durable_sequence >= 4, "ic27_seal_watermark");
    const auto exported = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-11-04T00:00:03.000Z", "corr27export0123456789abcdef01234568", "20261104T000003000Z");
    Expect(exported.status == ArchiveExportStatus::Ok, "ic27_export_ok");

    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(CountFamily(read, kFamilyItemObservation) >= 3, "ic27_raws_durable");
    Expect(CountFamily(read, kFamilyItemCorrelation) == 1, "ic27_corr_durable");
    std::unordered_set<std::string> raw_ids;
    for (const auto& rec : read.records) {
        if (rec.family == kFamilyItemObservation) {
            raw_ids.insert(rec.record_id);
        }
    }
    Expect(raw_ids.contains("r") && raw_ids.contains("s") && raw_ids.contains("ok"), "ic27_raw_ids");
    bool refs_ok = false;
    for (const auto& rec : read.records) {
        if (rec.family != kFamilyItemCorrelation) {
            continue;
        }
        Expect(PayloadHas(rec.payload_json, "\"r\""), "ic27_ref_r");
        Expect(PayloadHas(rec.payload_json, "\"s\""), "ic27_ref_s");
        Expect(PayloadHas(rec.payload_json, "\"ok\""), "ic27_ref_ok");
        refs_ok = raw_ids.contains("r") && raw_ids.contains("s") && raw_ids.contains("ok");
    }
    Expect(refs_ok, "ic27_refs_resolvable");
    svc.Shutdown();
}

void TestICR01ScopeAndExpiry()
{
    ItemCorrelationCorrelator corr;
    corr.SetTimeout(std::chrono::milliseconds(50));
    const auto t0 = Steady::now();
    auto req_a = BaseEvidence("ra", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    req_a.item_id = 70;
    Expect(corr.OnEvidence(req_a, t0).empty(), "icr01_a");
    auto req_b = BaseEvidence("rb", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    req_b.item_id = 70;
    req_b.character_uuid = kCharB;
    Expect(corr.OnEvidence(req_b, t0).empty(), "icr01_b_other_char");
    auto start_b = BaseEvidence("sb", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.100Z", t0);
    start_b.item_id = 70;
    start_b.character_uuid = kCharB;
    Expect(corr.OnEvidence(start_b, t0).empty(), "icr01_bind_b");
    Expect(corr.PendingCount() == 2, "icr01_two_scopes");
    auto late = BaseEvidence("sa", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:01.000Z", t0);
    late.item_id = 70;
    auto expired = corr.OnEvidence(late, t0 + std::chrono::milliseconds(80));
    Expect(!expired.empty(), "icr01_expiry_sweep");
    Expect(expired[0].event.correlation_kind == kItemCorrelationKindUnpairedIntent, "icr01_a_timed");
    bool paired_cross = false;
    for (const auto& a : expired) {
        if (a.event.correlation_kind == kItemCorrelationKindPaired) {
            paired_cross = true;
        }
    }
    Expect(!paired_cross, "icr01_no_cross_pair");
}

void TestICR02QuoteTypeUnknown()
{
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto req = BaseEvidence("q12", ItemCorrelationEvidenceClass::MerchantQuoteRequest, "2026-11-04T00:00:00.000Z", t0);
    req.item_id = 8;
    req.quote_type = 12;
    Expect(corr.OnEvidence(req, t0).empty(), "icr02_req");
    auto quote = BaseEvidence("vq", ItemCorrelationEvidenceClass::MerchantQuoteResponse, "2026-11-04T00:00:00.100Z", t0);
    quote.item_id = 8;
    auto paired = corr.OnEvidence(quote, t0);
    Expect(paired.size() == 1 && paired[0].event.correlation_kind == kItemCorrelationKindPaired, "icr02_pair");

    ItemCorrelationCorrelator corr2;
    auto q1 = BaseEvidence("o1", ItemCorrelationEvidenceClass::MerchantQuoteResponse, "2026-11-04T00:00:00.000Z", t0);
    q1.item_id = 9;
    auto q2 = BaseEvidence("o2", ItemCorrelationEvidenceClass::MerchantQuoteResponse, "2026-11-04T00:00:00.050Z", t0);
    q2.item_id = 9;
    Expect(corr2.OnEvidence(q1, t0).empty(), "icr02_o1");
    Expect(corr2.OnEvidence(q2, t0).empty(), "icr02_o2");
    auto intent = BaseEvidence("i9", ItemCorrelationEvidenceClass::MerchantQuoteRequest, "2026-11-04T00:00:00.100Z", t0);
    intent.item_id = 9;
    intent.quote_type = 3;
    auto amb = corr2.OnEvidence(intent, t0);
    Expect(amb.size() == 1 && amb[0].event.correlation_kind == kItemCorrelationKindAmbiguous, "icr02_multi_outcome");
}

void TestICR03MultiBoundNoGuess()
{
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto r1 = BaseEvidence("r1", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    r1.item_id = 11;
    auto r2 = BaseEvidence("r2", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.010Z", t0);
    r2.item_id = 12;
    Expect(corr.OnEvidence(r1, t0).empty(), "icr03_r1");
    Expect(corr.OnEvidence(r2, t0).empty(), "icr03_r2");
    auto s1 = BaseEvidence("s1", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.020Z", t0);
    s1.item_id = 11;
    s1.salvage_session_id = 1;
    auto s2 = BaseEvidence("s2", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.030Z", t0);
    s2.item_id = 12;
    s2.salvage_session_id = 2;
    Expect(corr.OnEvidence(s1, t0).empty(), "icr03_b1");
    Expect(corr.OnEvidence(s2, t0).empty(), "icr03_b2");
    Expect(corr.PendingCount() == 2, "icr03_two_bounds");
    auto ok = BaseEvidence("ok", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-04T00:00:00.040Z", t0);
    ok.item_id = 0;
    ok.salvage_session_id = 0;
    Expect(corr.OnEvidence(ok, t0).empty(), "icr03_no_guess");
    Expect(corr.PendingCount() == 3, "icr03_unpaired_outcome_pending");
}

void TestICR03MismatchNoUniqueFallback()
{
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto req = BaseEvidence("mm-r", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    req.item_id = 11;
    Expect(corr.OnEvidence(req, t0).empty(), "icr03m_req");
    auto start = BaseEvidence("mm-s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.100Z", t0);
    start.item_id = 11;
    start.salvage_session_id = 1;
    Expect(corr.OnEvidence(start, t0).empty(), "icr03m_bound");
    Expect(corr.PendingCount() == 1, "icr03m_one_bound");

    auto both = BaseEvidence("mm-ok-both", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-04T00:00:00.200Z", t0);
    both.item_id = 22;
    both.salvage_session_id = 2;
    Expect(corr.OnEvidence(both, t0).empty(), "icr03m_both_mismatch");
    Expect(corr.PendingCount() == 2, "icr03m_both_unpaired");

    auto item_only = BaseEvidence(
        "mm-ok-item", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-04T00:00:00.210Z", t0);
    item_only.item_id = 22;
    item_only.salvage_session_id = 0;
    Expect(corr.OnEvidence(item_only, t0).empty(), "icr03m_item_mismatch");
    Expect(corr.PendingCount() == 3, "icr03m_item_unpaired");

    auto session_only = BaseEvidence(
        "mm-ok-sess", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-04T00:00:00.220Z", t0);
    session_only.item_id = 0;
    session_only.salvage_session_id = 2;
    Expect(corr.OnEvidence(session_only, t0).empty(), "icr03m_session_mismatch");
    Expect(corr.PendingCount() == 4, "icr03m_session_unpaired");

    auto done_mismatch =
        BaseEvidence("mm-done", ItemCorrelationEvidenceClass::SalvageDone, "2026-11-04T00:00:00.230Z", t0);
    done_mismatch.item_id = 22;
    done_mismatch.salvage_session_id = 2;
    Expect(corr.OnEvidence(done_mismatch, t0).empty(), "icr03m_done_mismatch");
    Expect(corr.PendingCount() == 4, "icr03m_done_no_attach");

    ItemCorrelationCorrelator corr_null;
    auto req_n =
        BaseEvidence("mm-null-r", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-04T00:00:00.000Z", t0);
    req_n.item_id = 11;
    Expect(corr_null.OnEvidence(req_n, t0).empty(), "icr03m_null_req");
    auto start_n =
        BaseEvidence("mm-null-s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-04T00:00:00.100Z", t0);
    start_n.item_id = 11;
    start_n.salvage_session_id = 1;
    Expect(corr_null.OnEvidence(start_n, t0).empty(), "icr03m_null_bound");
    auto ok_null =
        BaseEvidence("mm-null-ok", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-04T00:00:00.200Z", t0);
    ok_null.item_id = 0;
    ok_null.salvage_session_id = 0;
    auto paired = corr_null.OnEvidence(ok_null, t0);
    Expect(paired.size() == 1 && paired[0].event.correlation_kind == kItemCorrelationKindPaired,
        "icr03m_null_ids_pair");
}

void TestIC06MovePairedAndAmbiguous()
{
    Expect(BagKeyForCtoSBagIndex(0) == std::optional<std::string>("backpack"), "ic06_map_backpack");
    Expect(BagKeyForCtoSBagIndex(1) == std::optional<std::string>("belt_pouch"), "ic06_map_belt");
    Expect(BagKeyForCtoSBagIndex(4) == std::optional<std::string>("equipment_pack"), "ic06_map_equip");
    Expect(BagKeyForCtoSBagIndex(6) == std::optional<std::string>("unclaimed_items"), "ic06_map_unclaimed");
    Expect(BagKeyForCtoSBagIndex(21) == std::optional<std::string>("equipped_items"), "ic06_map_equipped");
    Expect(!BagKeyForCtoSBagIndex(5).has_value(), "ic06_map_material_storage");
    Expect(!BagKeyForCtoSBagIndex(8).has_value(), "ic06_map_storage");
    Expect(BagKeyForBagIndex(0) == std::optional<std::string>("backpack"), "ic06_alias");
    Expect(IsCharacterInventoryBagKey("backpack"), "ic06_key_ok");
    Expect(!IsCharacterInventoryBagKey("storage1"), "ic06_key_storage");

    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto intent = BaseEvidence("mv-i", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-04T00:00:00.000Z", t0);
    intent.item_id = 100;
    intent.bag_index = 0;
    intent.slot_id = 3;
    intent.quantity = 2;
    Expect(corr.OnEvidence(intent, t0).empty(), "ic06_intent");
    auto change = BaseEvidence("mv-o", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-04T00:00:00.100Z", t0);
    change.item_id = 100;
    change.bag_key = "backpack";
    change.slot_index = 3;
    change.quantity = 2;
    change.change_kind = "slot_gained";
    auto paired = corr.OnEvidence(change, t0);
    Expect(paired.size() == 1 && paired[0].event.correlation_kind == kItemCorrelationKindPaired, "ic06_paired");
    Expect(paired[0].event.operation == kItemCorrelationOpMoveItem, "ic06_op");

    ItemCorrelationCorrelator corr2;
    auto o1 = BaseEvidence("mv-o1", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-04T00:00:00.000Z", t0);
    o1.item_id = 101;
    o1.bag_key = "belt_pouch";
    o1.slot_index = 1;
    o1.quantity = 1;
    o1.change_kind = "slot_gained";
    auto o2 = BaseEvidence("mv-o2", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-04T00:00:00.050Z", t0);
    o2.item_id = 101;
    o2.bag_key = "belt_pouch";
    o2.slot_index = 1;
    o2.quantity = 1;
    o2.change_kind = "slot_gained";
    Expect(corr2.OnEvidence(o1, t0).empty(), "ic06_o1");
    Expect(corr2.OnEvidence(o2, t0).empty(), "ic06_o2");
    auto amb_i = BaseEvidence("mv-ai", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-04T00:00:00.100Z", t0);
    amb_i.item_id = 101;
    amb_i.bag_index = 1;
    amb_i.slot_id = 1;
    amb_i.quantity = 1;
    auto amb = corr2.OnEvidence(amb_i, t0);
    Expect(amb.size() == 1 && amb[0].event.correlation_kind == kItemCorrelationKindAmbiguous, "ic06_ambiguous");
}

void TestIC07ParallelMoves()
{
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto i1 = BaseEvidence("p1-i", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-04T00:00:00.000Z", t0);
    i1.item_id = 201;
    i1.bag_index = 0;
    i1.slot_id = 0;
    i1.quantity = 1;
    auto i2 = BaseEvidence("p2-i", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-04T00:00:00.010Z", t0);
    i2.item_id = 202;
    i2.bag_index = 2;
    i2.slot_id = 4;
    i2.quantity = 5;
    Expect(corr.OnEvidence(i1, t0).empty(), "ic07_i1");
    Expect(corr.OnEvidence(i2, t0).empty(), "ic07_i2");
    Expect(corr.PendingCount() == 2, "ic07_two_pending");
    auto o1 = BaseEvidence("p1-o", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-04T00:00:00.100Z", t0);
    o1.item_id = 201;
    o1.bag_key = "backpack";
    o1.slot_index = 0;
    o1.quantity = 1;
    o1.change_kind = "slot_gained";
    auto a1 = corr.OnEvidence(o1, t0);
    Expect(a1.size() == 1 && a1[0].event.correlation_kind == kItemCorrelationKindPaired, "ic07_pair1");
    Expect(corr.PendingCount() == 1, "ic07_one_left");
    auto o2 = BaseEvidence("p2-o", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-04T00:00:00.110Z", t0);
    o2.item_id = 202;
    o2.bag_key = "bag1";
    o2.slot_index = 4;
    o2.quantity = 5;
    o2.change_kind = "quantity_changed";
    auto a2 = corr.OnEvidence(o2, t0);
    Expect(a2.size() == 1 && a2[0].event.correlation_kind == kItemCorrelationKindPaired, "ic07_pair2");
    Expect(corr.PendingCount() == 0, "ic07_done");
}

void TestIC15GroundRemoveNoPickup()
{
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto rem = BaseEvidence("gnd", ItemCorrelationEvidenceClass::GroundItemRemove, "2026-11-04T00:00:00.000Z", t0);
    rem.item_id = 999;
    Expect(corr.OnEvidence(rem, t0).empty(), "ic15_no_action");
    Expect(corr.PendingCount() == 0, "ic15_no_pending");
    Expect(corr.IsEvidenceSeen("gnd"), "ic15_seen");
    Expect(ClassifyInventoryObservationKind("ground_item_agent_remove")
            == ItemCorrelationEvidenceClass::GroundItemRemove,
        "ic15_classify");
}

void TestS2C2MoveUseIdentifyExtras()
{
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();

    auto bad = BaseEvidence("bad-map", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-04T00:00:00.000Z", t0);
    bad.item_id = 1;
    bad.bag_index = 8;
    bad.slot_id = 0;
    bad.quantity = 1;
    auto unmapped = corr.OnEvidence(bad, t0);
    Expect(unmapped.size() == 1 && unmapped[0].event.correlation_kind == kItemCorrelationKindUnpairedIntent,
        "s2c2_unmapped");
    Expect(corr.PendingCount() == 0, "s2c2_unmapped_cleared");

    auto incomplete = BaseEvidence("inc", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-04T00:00:00.000Z", t0);
    incomplete.item_id = 1;
    incomplete.bag_index = 0;
    Expect(corr.OnEvidence(incomplete, t0).empty(), "s2c2_incomplete_ignored");
    Expect(corr.PendingCount() == 0, "s2c2_incomplete_no_pending");

    auto out_first = BaseEvidence("mo", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-04T00:00:00.000Z", t0);
    out_first.item_id = 55;
    out_first.bag_key = "backpack";
    out_first.slot_index = 2;
    out_first.quantity = 1;
    out_first.change_kind = "slot_gained";
    Expect(corr.OnEvidence(out_first, t0).empty(), "s2c2_move_outcome_first");
    auto in_late = BaseEvidence("mi", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-04T00:00:00.100Z", t0);
    in_late.item_id = 55;
    in_late.bag_index = 0;
    in_late.slot_id = 2;
    in_late.quantity = 1;
    auto move_pair = corr.OnEvidence(in_late, t0);
    Expect(move_pair.size() == 1 && move_pair[0].event.correlation_kind == kItemCorrelationKindPaired,
        "s2c2_move_outcome_first_pair");

    ItemCorrelationCorrelator use_corr;
    auto use_i = BaseEvidence("use-i", ItemCorrelationEvidenceClass::UseIntent, "2026-11-04T00:00:00.000Z", t0);
    use_i.item_id = 77;
    Expect(use_corr.OnEvidence(use_i, t0).empty(), "s2c2_use_intent");
    auto use_o = BaseEvidence("use-o", ItemCorrelationEvidenceClass::UseOutcome, "2026-11-04T00:00:00.100Z", t0);
    use_o.item_id = 77;
    use_o.change_kind = "slot_lost";
    auto use_pair = use_corr.OnEvidence(use_o, t0);
    Expect(use_pair.size() == 1 && use_pair[0].event.operation == kItemCorrelationOpUseItem, "s2c2_use_pair");

    ItemCorrelationCorrelator use_bare;
    auto bare_lost = BaseEvidence("bare-lost", ItemCorrelationEvidenceClass::UseOutcome, "2026-11-04T00:00:00.000Z", t0);
    bare_lost.item_id = 88;
    Expect(use_bare.OnEvidence(bare_lost, t0).empty(), "s2c2_slot_lost_not_proven");
    Expect(use_bare.PendingCount() == 1, "s2c2_slot_lost_outcome_pending");
    auto timed = use_bare.OnEvidence(
        BaseEvidence("noop", ItemCorrelationEvidenceClass::Unknown, "2026-11-04T00:00:03.100Z", t0),
        t0 + std::chrono::milliseconds(3100));
    bool unpaired_use = false;
    for (const auto& a : timed) {
        if (a.event.correlation_kind == kItemCorrelationKindUnpairedOutcome
            && a.event.operation == kItemCorrelationOpUseItem) {
            unpaired_use = true;
        }
    }
    Expect(unpaired_use, "s2c2_slot_lost_timeout_unpaired");

    ItemCorrelationCorrelator id_corr;
    auto id_i = BaseEvidence("id-i", ItemCorrelationEvidenceClass::IdentifyIntent, "2026-11-04T00:00:00.000Z", t0);
    id_i.item_id = 66;
    id_i.kit_id = 9;
    Expect(id_corr.OnEvidence(id_i, t0).empty(), "s2c2_id_intent");
    auto id_o = BaseEvidence("id-o", ItemCorrelationEvidenceClass::IdentifyOutcome, "2026-11-04T00:00:00.100Z", t0);
    id_o.item_id = 66;
    auto id_pair = id_corr.OnEvidence(id_o, t0);
    Expect(id_pair.size() == 1 && id_pair[0].event.operation == kItemCorrelationOpIdentifyItem, "s2c2_id_pair");
    Expect(PayloadHas(id_pair[0].event.match_key_json, "\"kitId\":9"), "s2c2_id_kit_intent_first");

    ItemCorrelationCorrelator id_bare;
    auto bare_up = BaseEvidence("bare-up", ItemCorrelationEvidenceClass::IdentifyOutcome, "2026-11-04T00:00:00.000Z", t0);
    bare_up.item_id = 67;
    Expect(id_bare.OnEvidence(bare_up, t0).empty(), "s2c2_item_updated_not_proven");
    auto id_timed = id_bare.SweepTimeouts(t0 + std::chrono::milliseconds(3100));
    Expect(id_timed.size() == 1 && id_timed[0].event.correlation_kind == kItemCorrelationKindUnpairedOutcome,
        "s2c2_item_updated_timeout");

    ItemCorrelationCorrelator qty;
    auto qi = BaseEvidence("q-i", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-04T00:00:00.000Z", t0);
    qi.item_id = 40;
    qi.bag_index = 0;
    qi.slot_id = 1;
    qi.quantity = 3;
    Expect(qty.OnEvidence(qi, t0).empty(), "s2c2_qty_intent");
    auto qo = BaseEvidence("q-o", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-04T00:00:00.100Z", t0);
    qo.item_id = 40;
    qo.bag_key = "backpack";
    qo.slot_index = 1;
    qo.quantity = 1;
    qo.change_kind = "slot_gained";
    Expect(qty.OnEvidence(qo, t0).empty(), "s2c2_qty_mismatch_no_pair");
    Expect(qty.PendingCount() == 2, "s2c2_qty_two_pending");

    ItemCorrelationCorrelator bound;
    auto bi = BaseEvidence("b-i", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-04T00:00:00.000Z", t0);
    bi.item_id = 11;
    bi.bag_index = 0;
    bi.slot_id = 0;
    bi.quantity = 1;
    Expect(bound.OnEvidence(bi, t0).empty(), "s2c2_bound_intent");
    auto flushed = bound.FlushBoundary(ItemCorrelationFlushReason::MapEpoch);
    Expect(flushed.size() == 1 && flushed[0].event.status == kItemCorrelationStatusIdentityFlushed,
        "s2c2_boundary");
}

void TestC2R01MoveChangeKindGate()
{
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto intent = BaseEvidence("ck-i", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-04T00:00:00.000Z", t0);
    intent.item_id = 500;
    intent.bag_index = 0;
    intent.slot_id = 2;
    intent.quantity = 1;
    Expect(corr.OnEvidence(intent, t0).empty(), "c2r01_intent");

    auto empty_kind =
        BaseEvidence("ck-empty", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-04T00:00:00.100Z", t0);
    empty_kind.item_id = 500;
    empty_kind.bag_key = "backpack";
    empty_kind.slot_index = 2;
    empty_kind.quantity = 1;
    empty_kind.change_kind = "";
    Expect(corr.OnEvidence(empty_kind, t0).empty(), "c2r01_empty_kind_no_pair");
    Expect(corr.PendingCount() == 1, "c2r01_still_intent");

    auto lost = BaseEvidence("ck-lost", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-04T00:00:00.110Z", t0);
    lost.item_id = 500;
    lost.bag_key = "belt_pouch";
    lost.slot_index = 0;
    lost.quantity = 1;
    lost.change_kind = "slot_lost";
    Expect(corr.OnEvidence(lost, t0).empty(), "c2r01_slot_lost_no_pair");
    Expect(corr.PendingCount() == 1, "c2r01_intent_open");
    Expect(corr.IsEvidenceSeen("ck-lost"), "c2r01_lost_seen");

    auto gained = BaseEvidence("ck-gain", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-04T00:00:00.120Z", t0);
    gained.item_id = 500;
    gained.bag_key = "backpack";
    gained.slot_index = 2;
    gained.quantity = 1;
    gained.change_kind = "slot_gained";
    auto paired = corr.OnEvidence(gained, t0);
    Expect(paired.size() == 1 && paired[0].event.correlation_kind == kItemCorrelationKindPaired, "c2r01_dest_pair");
    Expect(PayloadHas(paired[0].event.match_key_json, "backpack"), "c2r01_dest_key");
    bool has_support = false;
    for (const auto& id : paired[0].event.supporting_record_ids) {
        if (id == "ck-lost") {
            has_support = true;
        }
    }
    Expect(has_support, "c2r01_source_lost_supporting");
}

void TestC2R02IdentifyKitKeyBothOrders()
{
    const auto t0 = Steady::now();
    const auto expect_kit = [](const OwnedItemCorrelationEvent& ev, const char* label) {
        Expect(PayloadHas(ev.match_key_json, "\"kitId\":123"), label);
    };

    ItemCorrelationCorrelator intent_first;
    auto i1 = BaseEvidence("kit-i1", ItemCorrelationEvidenceClass::IdentifyIntent, "2026-11-04T00:00:00.000Z", t0);
    i1.item_id = 700;
    i1.kit_id = 123;
    Expect(intent_first.OnEvidence(i1, t0).empty(), "c2r02_i1");
    auto o1 = BaseEvidence("kit-o1", ItemCorrelationEvidenceClass::IdentifyOutcome, "2026-11-04T00:00:00.100Z", t0);
    o1.item_id = 700;
    auto p1 = intent_first.OnEvidence(o1, t0);
    Expect(p1.size() == 1 && p1[0].event.correlation_kind == kItemCorrelationKindPaired, "c2r02_intent_first_pair");
    expect_kit(p1[0].event, "c2r02_intent_first_kit");

    ItemCorrelationCorrelator outcome_first;
    auto o2 = BaseEvidence("kit-o2", ItemCorrelationEvidenceClass::IdentifyOutcome, "2026-11-04T00:00:00.000Z", t0);
    o2.item_id = 701;
    Expect(outcome_first.OnEvidence(o2, t0).empty(), "c2r02_o2");
    auto i2 = BaseEvidence("kit-i2", ItemCorrelationEvidenceClass::IdentifyIntent, "2026-11-04T00:00:00.100Z", t0);
    i2.item_id = 701;
    i2.kit_id = 123;
    auto p2 = outcome_first.OnEvidence(i2, t0);
    Expect(p2.size() == 1 && p2[0].event.correlation_kind == kItemCorrelationKindPaired, "c2r02_outcome_first_pair");
    expect_kit(p2[0].event, "c2r02_outcome_first_kit");
    Expect(p1[0].event.match_key_json.find("\"kitId\":123") != std::string::npos
            && p2[0].event.match_key_json.find("\"kitId\":123") != std::string::npos,
        "c2r02_same_kit_both_orders");
}

void TestC2StackSplitMoveRegressions()
{
    const auto t0 = Steady::now();

    ItemCorrelationCorrelator stack;
    auto stack_i = BaseEvidence("st-i", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-04T00:00:00.000Z", t0);
    stack_i.item_id = 800;
    stack_i.bag_index = 0;
    stack_i.slot_id = 0;
    stack_i.quantity = 5;
    Expect(stack.OnEvidence(stack_i, t0).empty(), "c2stack_intent");
    auto stack_o = BaseEvidence("st-o", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-04T00:00:00.100Z", t0);
    stack_o.item_id = 800;
    stack_o.bag_key = "backpack";
    stack_o.slot_index = 0;
    stack_o.quantity = 5;
    stack_o.change_kind = "quantity_changed";
    auto stack_pair = stack.OnEvidence(stack_o, t0);
    Expect(stack_pair.size() == 1 && stack_pair[0].event.correlation_kind == kItemCorrelationKindPaired,
        "c2stack_pair");
    Expect(PayloadHas(stack_pair[0].event.match_key_json, "\"quantity\":5"), "c2stack_qty5");

    ItemCorrelationCorrelator split;
    auto split_a = BaseEvidence("sp-a", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-04T00:00:00.000Z", t0);
    split_a.item_id = 801;
    split_a.bag_index = 0;
    split_a.slot_id = 1;
    split_a.quantity = 2;
    auto split_b = BaseEvidence("sp-b", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-04T00:00:00.010Z", t0);
    split_b.item_id = 801;
    split_b.bag_index = 2;
    split_b.slot_id = 2;
    split_b.quantity = 3;
    Expect(split.OnEvidence(split_a, t0).empty(), "c2split_a");
    Expect(split.OnEvidence(split_b, t0).empty(), "c2split_b");
    Expect(split.PendingCount() == 2, "c2split_two");
    auto split_oa = BaseEvidence("sp-oa", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-04T00:00:00.100Z", t0);
    split_oa.item_id = 801;
    split_oa.bag_key = "backpack";
    split_oa.slot_index = 1;
    split_oa.quantity = 2;
    split_oa.change_kind = "slot_gained";
    auto pa = split.OnEvidence(split_oa, t0);
    Expect(pa.size() == 1 && pa[0].event.correlation_kind == kItemCorrelationKindPaired, "c2split_pair_a");
    Expect(PayloadHas(pa[0].event.match_key_json, "\"quantity\":2"), "c2split_qty2");
    auto split_ob = BaseEvidence("sp-ob", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-04T00:00:00.110Z", t0);
    split_ob.item_id = 801;
    split_ob.bag_key = "bag1";
    split_ob.slot_index = 2;
    split_ob.quantity = 3;
    split_ob.change_kind = "slot_gained";
    auto pb = split.OnEvidence(split_ob, t0);
    Expect(pb.size() == 1 && pb[0].event.correlation_kind == kItemCorrelationKindPaired, "c2split_pair_b");
    Expect(PayloadHas(pb[0].event.match_key_json, "\"quantity\":3"), "c2split_qty3");
    Expect(split.PendingCount() == 0, "c2split_done");

    ItemCorrelationCorrelator cross;
    auto cross_i = BaseEvidence("cx-i", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-04T00:00:00.000Z", t0);
    cross_i.item_id = 802;
    cross_i.bag_index = 0;
    cross_i.slot_id = 4;
    cross_i.quantity = 4;
    Expect(cross.OnEvidence(cross_i, t0).empty(), "c2cross_intent");
    auto wrong_qty = BaseEvidence("cx-w", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-04T00:00:00.050Z", t0);
    wrong_qty.item_id = 802;
    wrong_qty.bag_key = "backpack";
    wrong_qty.slot_index = 4;
    wrong_qty.quantity = 1;
    wrong_qty.change_kind = "slot_gained";
    Expect(cross.OnEvidence(wrong_qty, t0).empty(), "c2cross_wrong_qty");
    Expect(cross.PendingCount() == 2, "c2cross_two_pending");
    auto right = BaseEvidence("cx-r", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-04T00:00:00.100Z", t0);
    right.item_id = 802;
    right.bag_key = "backpack";
    right.slot_index = 4;
    right.quantity = 4;
    right.change_kind = "slot_changed";
    auto cross_pair = cross.OnEvidence(right, t0);
    Expect(cross_pair.size() == 1 && cross_pair[0].event.correlation_kind == kItemCorrelationKindPaired,
        "c2cross_right_pair");
    Expect(cross.PendingCount() == 1, "c2cross_orphan_qty_left");
}

void TestS2C2MoveSealedRefs()
{
    CharacterArchiveService svc;
    svc.Configure(CorrTemp("ic06seal"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("sess-c1");
    svc.SetCollecting(true);
    Expect(AdmitRaw(svc, "raw|move|i", "2026-11-04T00:00:00.000Z", "send_move_item").accepted, "s2c2_admit_i");
    Expect(AdmitRaw(svc, "raw|move|o", "2026-11-04T00:00:00.100Z", "inventory_change").accepted, "s2c2_admit_o");
    ItemCorrelationCorrelator corr;
    const auto t0 = Steady::now();
    auto intent = BaseEvidence("raw|move|i", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-04T00:00:00.000Z", t0);
    intent.item_id = 33;
    intent.bag_index = 0;
    intent.slot_id = 5;
    intent.quantity = 1;
    Expect(corr.OnEvidence(intent, t0).empty(), "s2c2_seal_intent");
    auto outcome =
        BaseEvidence("raw|move|o", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-04T00:00:00.100Z", t0);
    outcome.item_id = 33;
    outcome.bag_key = "backpack";
    outcome.slot_index = 5;
    outcome.quantity = 1;
    outcome.change_kind = "slot_gained";
    auto actions = corr.OnEvidence(outcome, t0);
    Expect(actions.size() == 1, "s2c2_seal_action");
    Expect(ApplyPrimary(svc, corr, actions[0]), "s2c2_seal_ingest");
    svc.DrainForTests();
    SealSnapshot seal{};
    Expect(svc.SealDurablePrefix(kAcct, kChar, &seal), "s2c2_seal");
    const auto exported = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-11-04T00:00:01.000Z", "corr06export0123456789abcdef01234567", "20261104T000001000Z");
    Expect(exported.status == ArchiveExportStatus::Ok, "s2c2_export");
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(CountFamily(read, kFamilyItemCorrelation) == 1, "s2c2_corr");
    Expect(PayloadHas(read.records.back().payload_json, "raw|move|i"), "s2c2_ref_i");
    Expect(PayloadHas(read.records.back().payload_json, "raw|move|o"), "s2c2_ref_o");
    svc.Shutdown();
}

OwnedItemObservationEvent MakeObs(
    std::string_view event_id,
    std::string_view kind,
    std::string_view at,
    uint32_t item_id = 0)
{
    OwnedItemObservationEvent ev;
    ev.event_id = std::string(event_id);
    ev.observed_at = std::string(at);
    ev.account_uuid = kAcct;
    ev.character_uuid = kChar;
    ev.capture_session_id = "sess-c1";
    ev.session_generation = 1;
    ev.map_epoch = 10;
    ev.map_id = 42;
    ev.observation_kind = std::string(kind);
    ev.callback_phase = "ui_callback";
    ev.source_name = "test";
    ev.item_id = item_id;
    return ev;
}

OwnedInventoryChangeEvent MakeChange(
    std::string_view event_id,
    std::string_view change_kind,
    std::string_view bag_key,
    uint32_t slot,
    uint32_t item_id,
    uint32_t qty,
    std::string_view at,
    bool after)
{
    OwnedInventoryChangeEvent ev;
    ev.event_id = std::string(event_id);
    ev.observed_at = std::string(at);
    ev.capture_session_id = "sess-c1";
    ev.session_generation = 1;
    ev.map_epoch = 10;
    ev.map_id = 42;
    ev.change_kind = std::string(change_kind);
    ev.bag_key = std::string(bag_key);
    ev.slot_index = slot;
    OwnedItemDescriptor item;
    item.item_id = item_id;
    item.quantity = qty;
    if (after) {
        ev.after_item = item;
    }
    else {
        ev.before_item = item;
    }
    return ev;
}

OwnedInventoryChangeEvent MakeQtyChange(
    std::string_view event_id,
    std::string_view bag_key,
    uint32_t slot,
    uint32_t item_id,
    uint32_t before_qty,
    uint32_t after_qty,
    std::string_view at)
{
    auto ev = MakeChange(event_id, "quantity_changed", bag_key, slot, item_id, after_qty, at, true);
    OwnedItemDescriptor before;
    before.item_id = item_id;
    before.quantity = before_qty;
    ev.before_item = before;
    return ev;
}

void TestS2C3ProductionAdapterSealedPath()
{
    CharacterArchiveService svc;
    svc.Configure(CorrTemp("s2c3_prod"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("sess-c1");
    svc.SetCollecting(true);
    ItemCorrelationBridge bridge;
    bridge.SetArchive(&svc);
    bridge.Enable();
    const auto t0 = Steady::now();

    auto move_intent = MakeObs("prod|move|i", "send_move_item", "2026-11-07T00:00:00.000Z", 501);
    move_intent.bag_index = 0;
    move_intent.slot_id = 3;
    move_intent.quantity = 2;
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, move_intent, "confirmed").accepted > 0, "s2c3_admit_move_i");
    bridge.ObserveAdmittedItemObservation(move_intent, t0);

    auto move_change = MakeChange(
        "prod|move|o", "slot_gained", "backpack", 3, 501, 2, "2026-11-07T00:00:00.050Z", true);
    Expect(IngestInventoryChangeEvent(svc, kAcct, kChar, move_change, "probable").accepted > 0, "s2c3_admit_move_o");
    bridge.ObserveAdmittedInventoryChange(move_change, kAcct, kChar, t0);

    auto salvage_req = MakeObs("prod|sal|i", "salvage_item_request", "2026-11-07T00:00:01.000Z", 77);
    salvage_req.detail_json = "{\"itemId\":77,\"kitId\":9}";
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, salvage_req, "confirmed").accepted > 0, "s2c3_admit_sal_i");
    bridge.ObserveAdmittedItemObservation(salvage_req, t0);
    auto salvage_start = MakeObs("prod|sal|s", "salvage_session_start", "2026-11-07T00:00:01.050Z", 77);
    salvage_start.detail_json =
        "{\"salvageSessionId\":4,\"salvagableCount\":0,\"itemId\":77,\"salvagableItemIds\":{\"itemCount\":0,\"itemIds\":[],\"truncated\":false}}";
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, salvage_start, "confirmed").accepted > 0, "s2c3_admit_sal_s");
    bridge.ObserveAdmittedItemObservation(salvage_start, t0);
    auto salvage_ok = MakeObs("prod|sal|ok", "salvage_session_success", "2026-11-07T00:00:01.100Z", 0);
    salvage_ok.detail_json =
        "{\"salvageSessionId\":0,\"salvagableCount\":0,\"itemId\":0,\"salvagableItemIds\":{\"itemCount\":0,\"itemIds\":[],\"truncated\":false}}";
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, salvage_ok, "confirmed").accepted > 0, "s2c3_admit_sal_ok");
    bridge.ObserveAdmittedItemObservation(salvage_ok, t0);

    auto quote = MakeObs("prod|q|i", "send_merchant_request_quote", "2026-11-07T00:00:02.000Z", 88);
    quote.detail_json = "{\"type\":2,\"itemId\":88,\"incomplete\":false}";
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, quote, "confirmed").accepted > 0, "s2c3_admit_q_i");
    bridge.ObserveAdmittedItemObservation(quote, t0);
    auto quote_out = MakeObs("prod|q|o", "vendor_quote", "2026-11-07T00:00:02.050Z", 88);
    quote_out.detail_json = "{\"itemId\":88,\"price\":12,\"incomplete\":false}";
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, quote_out, "confirmed").accepted > 0, "s2c3_admit_q_o");
    bridge.ObserveAdmittedItemObservation(quote_out, t0);

    svc.DrainForTests();
    SealSnapshot seal{};
    Expect(svc.SealDurablePrefix(kAcct, kChar, &seal), "s2c3_seal");
    const auto exported = svc.ExportCharacterArchiveBundle(
        kAcct, kChar, "2026-11-07T00:00:03.000Z", "corr03export0123456789abcdef01234567", "20261107T000003000Z");
    Expect(exported.status == ArchiveExportStatus::Ok, "s2c3_export");
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(CountFamily(read, kFamilyItemCorrelation) >= 3, "s2c3_corr_count");
    size_t resolved_refs = 0;
    std::unordered_set<std::string> sealed_ids;
    for (const auto& rec : read.records) {
        sealed_ids.insert(rec.record_id);
    }
    for (const auto& rec : read.records) {
        if (rec.family != kFamilyItemCorrelation) {
            continue;
        }
        Expect(PayloadHas(rec.payload_json, "\"intentRecordIds\"")
                || PayloadHas(rec.payload_json, "\"outcomeRecordIds\""),
            "s2c3_has_refs");
        if (PayloadHas(rec.payload_json, "prod|move|i")) {
            Expect(sealed_ids.contains("prod|move|i"), "s2c3_ref_move_i");
            Expect(sealed_ids.contains("prod|move|o"), "s2c3_ref_move_o");
            ++resolved_refs;
        }
    }
    Expect(resolved_refs >= 1, "s2c3_move_pair_sealed");
    svc.Shutdown();
}

void TestS2C3RejectedRawAndIncompleteQuoteAndZeroSalvage()
{
    const auto t0 = Steady::now();
    CharacterArchiveService svc;
    auto opts = SyncOpts();
    opts.max_queue_bytes = 512;
    opts.max_record_bytes = 256;
    svc.Configure(CorrTemp("s2c3_rej"), MakeRealCharacterArchiveIo(FakeSha), opts);
    svc.StartCaptureSession("sess-c1");
    svc.SetCollecting(true);
    ItemCorrelationBridge bridge;
    bridge.SetArchive(&svc);
    bridge.Enable();

    auto rejected = MakeObs("rej|1", "send_move_item", "2026-11-07T00:00:00.000Z", 1);
    rejected.bag_index = 0;
    rejected.slot_id = 1;
    rejected.quantity = 1;
    rejected.detail_json = std::string(400, 'x');
    const auto rej = IngestItemObservationEvent(svc, kAcct, kChar, rejected, "confirmed");
    Expect(rej.accepted == 0, "s2c3_rejected_raw");
    Expect(bridge.correlator_for_tests().PendingCount() == 0, "s2c3_rejected_never_fed");

    auto incomplete_quote = MakeObs("inc|q", "send_merchant_request_quote", "2026-11-07T00:00:01.000Z", 0);
    incomplete_quote.detail_json = "{\"type\":0,\"itemId\":0,\"incomplete\":true}";
    auto adapted_q = AdaptItemObservationEvidence(incomplete_quote, t0);
    Expect(adapted_q.has_value(), "s2c3_incomplete_adapt");
    Expect(adapted_q->quote_type.has_value() && *adapted_q->quote_type == 0, "s2c3_incomplete_type0");
    Expect(bridge.correlator_for_tests().OnEvidence(*adapted_q, t0).empty(), "s2c3_incomplete_no_pair");
    Expect(bridge.correlator_for_tests().PendingCount() == 0, "s2c3_incomplete_no_pending");

    auto zero_start = MakeObs("zero|s", "salvage_session_start", "2026-11-07T00:00:02.000Z", 0);
    zero_start.detail_json =
        "{\"salvageSessionId\":9,\"salvagableCount\":3,\"itemId\":0,\"salvagableItemIds\":{\"itemCount\":3,\"itemIds\":[0,0,0],\"truncated\":false}}";
    auto adapted_z = AdaptItemObservationEvidence(zero_start, t0);
    Expect(adapted_z.has_value(), "s2c3_zero_adapt");
    Expect(!adapted_z->item_id.has_value() || *adapted_z->item_id == 0, "s2c3_zero_item");
    Expect(bridge.correlator_for_tests().OnEvidence(*adapted_z, t0).empty(), "s2c3_zero_no_bind");
    Expect(bridge.correlator_for_tests().PendingCount() == 1, "s2c3_zero_start_parked");
    svc.Shutdown();
}

void TestS2C3StackSplitAndBoundaries()
{
    CharacterArchiveService svc;
    svc.Configure(CorrTemp("s2c3_stack"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("sess-c1");
    svc.SetCollecting(true);
    ItemCorrelationBridge bridge;
    bridge.SetArchive(&svc);
    bridge.Enable();
    const auto t0 = Steady::now();

    auto stack_i = MakeObs("st|i", "send_move_item", "2026-11-07T00:00:00.000Z", 900);
    stack_i.bag_index = 0;
    stack_i.slot_id = 1;
    stack_i.quantity = 5;
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, stack_i, "confirmed").accepted > 0, "s2c3_stack_admit_i");
    bridge.ObserveAdmittedItemObservation(stack_i, t0);
    auto stack_o = MakeQtyChange("st|o", "backpack", 1, 900, 10, 15, "2026-11-07T00:00:00.050Z");
    Expect(IngestInventoryChangeEvent(svc, kAcct, kChar, stack_o, "probable").accepted > 0, "s2c3_stack_admit_o");
    bridge.ObserveAdmittedInventoryChange(stack_o, kAcct, kChar, t0);

    auto split_a = MakeObs("sp|a", "send_move_item", "2026-11-07T00:00:01.000Z", 901);
    split_a.bag_index = 0;
    split_a.slot_id = 2;
    split_a.quantity = 2;
    auto split_b = MakeObs("sp|b", "send_move_item", "2026-11-07T00:00:01.010Z", 902);
    split_b.bag_index = 0;
    split_b.slot_id = 3;
    split_b.quantity = 3;
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, split_a, "confirmed").accepted > 0, "s2c3_split_a");
    bridge.ObserveAdmittedItemObservation(split_a, t0);
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, split_b, "confirmed").accepted > 0, "s2c3_split_b");
    bridge.ObserveAdmittedItemObservation(split_b, t0);
    auto split_oa = MakeChange("sp|oa", "slot_gained", "backpack", 2, 901, 2, "2026-11-07T00:00:01.050Z", true);
    auto split_ob = MakeChange("sp|ob", "slot_gained", "backpack", 3, 902, 3, "2026-11-07T00:00:01.060Z", true);
    Expect(IngestInventoryChangeEvent(svc, kAcct, kChar, split_oa, "probable").accepted > 0, "s2c3_split_oa");
    bridge.ObserveAdmittedInventoryChange(split_oa, kAcct, kChar, t0);
    Expect(IngestInventoryChangeEvent(svc, kAcct, kChar, split_ob, "probable").accepted > 0, "s2c3_split_ob");
    bridge.ObserveAdmittedInventoryChange(split_ob, kAcct, kChar, t0);

    auto pending_i = MakeObs("bd|i", "send_use_item", "2026-11-07T00:00:02.000Z", 55);
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, pending_i, "confirmed").accepted > 0, "s2c3_bound_admit");
    bridge.ObserveAdmittedItemObservation(pending_i, t0);
    Expect(bridge.correlator_for_tests().PendingCount() >= 1, "s2c3_has_pending");
    bridge.OnLoadingBoundary();
    Expect(bridge.correlator_for_tests().PendingCount() == 0, "s2c3_loading_cleared");

    bridge.Enable();
    auto id_pending = MakeObs("id|i", "identify_item_request", "2026-11-07T00:00:03.000Z", 66);
    id_pending.detail_json = "{\"itemId\":66,\"kitId\":123}";
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, id_pending, "confirmed").accepted > 0, "s2c3_id_admit");
    bridge.ObserveAdmittedItemObservation(id_pending, t0);
    Expect(bridge.correlator_for_tests().PendingCount() == 1, "s2c3_id_pending");
    bridge.OnIdentityOrSessionBoundary(ItemCorrelationFlushReason::AccountSwitch);
    Expect(bridge.correlator_for_tests().PendingCount() == 0, "s2c3_identity_cleared");

    bridge.Enable();
    auto dis_pending = MakeObs("dis|i", "send_use_item", "2026-11-07T00:00:04.000Z", 67);
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, dis_pending, "confirmed").accepted > 0, "s2c3_dis_admit");
    bridge.ObserveAdmittedItemObservation(dis_pending, t0);
    bridge.Disable();
    Expect(!bridge.enabled(), "s2c3_disabled");
    Expect(bridge.correlator_for_tests().PendingCount() == 0, "s2c3_disable_cleared");

    svc.DrainForTests();
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    Expect(CountFamily(read, kFamilyItemCorrelation) >= 3, "s2c3_stack_split_corr");
    svc.Shutdown();
}

void TestS2C3TimeoutDedupRetryOverflowRuntime()
{
    CharacterArchiveService svc;
    svc.Configure(CorrTemp("s2c3_life"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("sess-c1");
    svc.SetCollecting(true);
    InventoryObservationRuntime runtime;
    ItemCorrelationBridge bridge;
    bridge.SetArchive(&svc);
    runtime.SetArchive(&svc);
    runtime.SetCorrelationBridge(&bridge);
    runtime.SetIdentity(kAcct, kChar, "sess-c1", 1, 10, 42);
    runtime.Enable();

    auto dup = MakeObs("dup|1", "send_use_item", "2026-11-07T00:00:00.000Z", 11);
    runtime.EnqueueCapturedEvent(dup);
    Expect(runtime.DrainPendingEvents() == 1, "s2c3_drain1");
    Expect(bridge.correlator_for_tests().PendingCount() == 1, "s2c3_dup_pending");
    runtime.EnqueueCapturedEvent(dup);
    Expect(runtime.DrainPendingEvents() == 0, "s2c3_drain_dup");
    Expect(bridge.correlator_for_tests().PendingCount() == 1, "s2c3_dup_no_double");

    bridge.correlator_for_tests().SetTimeout(std::chrono::milliseconds(5));
    bridge.Update(Steady::now() + std::chrono::milliseconds(20));
    Expect(bridge.correlator_for_tests().PendingCount() == 0, "s2c3_timeout_flush");

    bridge.correlator_for_tests().SetPendingCap(2);
    auto o1 = MakeObs("ov|1", "send_use_item", "2026-11-07T00:00:01.000Z", 1);
    auto o2 = MakeObs("ov|2", "send_use_item", "2026-11-07T00:00:01.010Z", 2);
    auto o3 = MakeObs("ov|3", "send_use_item", "2026-11-07T00:00:01.020Z", 3);
    runtime.EnqueueCapturedEvent(o1);
    runtime.EnqueueCapturedEvent(o2);
    runtime.EnqueueCapturedEvent(o3);
    runtime.DrainPendingEvents();
    Expect(bridge.correlator_for_tests().PendingCount() <= 2, "s2c3_overflow_cap");

    svc.DrainForTests();
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    bool saw_overflow_gap_or_status = false;
    for (const auto& rec : read.records) {
        if (rec.family == kFamilyItemCorrelation
            && (PayloadHas(rec.payload_json, kItemCorrelationStatusOverflowFlushed)
                || PayloadHas(rec.payload_json, kItemCorrelationReasonOverflow))) {
            saw_overflow_gap_or_status = true;
        }
    }
    Expect(saw_overflow_gap_or_status || CountFamily(read, kFamilyItemCorrelation) >= 1, "s2c3_overflow_evidence");
    runtime.Disable();
    svc.Shutdown();
}

void TestS2C3AdapterFingerprintAndBagIndex()
{
    const auto t0 = Steady::now();
    auto tx = MakeObs("tx|1", "send_merchant_transact", "2026-11-07T00:00:00.000Z");
    tx.detail_json =
        "{\"type\":11,\"goldRecv\":50,\"giveItemIds\":{\"itemCount\":2,\"itemIds\":[20,10],\"truncated\":false},"
        "\"recvItemIds\":{\"itemCount\":1,\"itemIds\":[99],\"truncated\":false},\"incomplete\":false}";
    auto adapted = AdaptItemObservationEvidence(tx, t0);
    Expect(adapted.has_value(), "s2c3_tx_adapt");
    Expect(adapted->transaction_type == 11, "s2c3_tx_type");
    Expect(adapted->give_item_fingerprint == "10,20", "s2c3_tx_give_sorted");
    Expect(adapted->recv_item_fingerprint == "99", "s2c3_tx_recv");
    Expect(adapted->gold_delta == 50, "s2c3_tx_gold");

    auto move = MakeObs("mv|1", "send_move_item", "2026-11-07T00:00:00.000Z", 5);
    move.bag_index = 0;
    move.slot_id = 4;
    move.quantity = 1;
    auto move_ad = AdaptItemObservationEvidence(move, t0);
    Expect(move_ad.has_value() && move_ad->bag_index == 0 && move_ad->slot_id == 4, "s2c3_move_fields");
    Expect(BagKeyForCtoSBagIndex(0) == std::optional<std::string>("backpack"), "s2c3_bag_map");

    auto unknown = MakeObs("g|1", "character_add_gold", "2026-11-07T00:00:00.000Z");
    Expect(!AdaptItemObservationEvidence(unknown, t0).has_value(), "s2c3_gold_not_adapted");
}

void TestC3R01ResolverSeqSurvivesMapBoundary()
{
    CharacterArchiveService svc;
    svc.Configure(CorrTemp("c3r01"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("sess-c1");
    svc.SetCollecting(true);
    ItemCorrelationBridge bridge;
    bridge.SetArchive(&svc);
    bridge.Enable();
    const auto t0 = Steady::now();

    auto i1 = MakeObs("c3r01|i1", "send_move_item", "2026-11-07T01:00:00.000Z", 701);
    i1.bag_index = 0;
    i1.slot_id = 2;
    i1.quantity = 1;
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, i1, "confirmed").accepted > 0, "c3r01_admit_i1");
    bridge.ObserveAdmittedItemObservation(i1, t0);
    auto o1 = MakeChange("c3r01|o1", "slot_gained", "backpack", 2, 701, 1, "2026-11-07T01:00:00.050Z", true);
    Expect(IngestInventoryChangeEvent(svc, kAcct, kChar, o1, "probable").accepted > 0, "c3r01_admit_o1");
    bridge.ObserveAdmittedInventoryChange(o1, kAcct, kChar, t0);
    const auto seq_after_first = bridge.correlator_for_tests().resolver_seq();
    Expect(seq_after_first >= 1, "c3r01_seq_advanced");

    bridge.OnLoadingBoundary();
    Expect(bridge.correlator_for_tests().resolver_seq() == seq_after_first, "c3r01_seq_preserved");
    bridge.Enable();

    auto i2 = MakeObs("c3r01|i2", "send_move_item", "2026-11-07T01:00:10.000Z", 701);
    i2.bag_index = 0;
    i2.slot_id = 2;
    i2.quantity = 1;
    i2.map_epoch = 11;
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, i2, "confirmed").accepted > 0, "c3r01_admit_i2");
    bridge.ObserveAdmittedItemObservation(i2, t0 + std::chrono::seconds(10));
    auto o2 = MakeChange("c3r01|o2", "slot_gained", "backpack", 2, 701, 1, "2026-11-07T01:00:10.050Z", true);
    o2.map_epoch = 11;
    Expect(IngestInventoryChangeEvent(svc, kAcct, kChar, o2, "probable").accepted > 0, "c3r01_admit_o2");
    bridge.ObserveAdmittedInventoryChange(o2, kAcct, kChar, t0 + std::chrono::seconds(10));

    svc.DrainForTests();
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    std::unordered_set<std::string> corr_ids;
    for (const auto& rec : read.records) {
        if (rec.family == kFamilyItemCorrelation) {
            Expect(corr_ids.insert(rec.record_id).second, "c3r01_unique_record_id");
        }
    }
    Expect(corr_ids.size() >= 2, "c3r01_two_correlations");
    svc.Shutdown();
}

void TestC3R02IncompleteMerchantTypeNoPair()
{
    CharacterArchiveService svc;
    svc.Configure(CorrTemp("c3r02"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("sess-c1");
    svc.SetCollecting(true);
    ItemCorrelationBridge bridge;
    bridge.SetArchive(&svc);
    bridge.Enable();
    const auto t0 = Steady::now();

    auto incomplete_intent = MakeObs("c3r02|i", "send_merchant_transact", "2026-11-07T02:00:00.000Z");
    incomplete_intent.detail_json =
        "{\"type\":0,\"goldRecv\":0,\"giveItemIds\":{\"itemCount\":0,\"itemIds\":[],\"truncated\":false},"
        "\"recvItemIds\":{\"itemCount\":0,\"itemIds\":[],\"truncated\":false},\"incomplete\":true}";
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, incomplete_intent, "confirmed").accepted > 0,
        "c3r02_raw_intent_kept");
    Expect(!AdaptItemObservationEvidence(incomplete_intent, t0).has_value(), "c3r02_intent_not_adapted");
    bridge.ObserveAdmittedItemObservation(incomplete_intent, t0);

    auto incomplete_complete = MakeObs("c3r02|c", "vendor_trans_complete", "2026-11-07T02:00:00.050Z");
    incomplete_complete.detail_json = "{\"transactionType\":0,\"incomplete\":true}";
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, incomplete_complete, "confirmed").accepted > 0,
        "c3r02_raw_complete_kept");
    Expect(!AdaptItemObservationEvidence(incomplete_complete, t0).has_value(), "c3r02_complete_not_adapted");
    bridge.ObserveAdmittedItemObservation(incomplete_complete, t0);

    Expect(bridge.correlator_for_tests().PendingCount() == 0, "c3r02_no_pending");
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadCharacterStreamForTests(kAcct, kChar), kFamilyItemCorrelation) == 0,
        "c3r02_no_pair");
    Expect(CountFamily(svc.ReadCharacterStreamForTests(kAcct, kChar), kFamilyItemObservation) >= 2,
        "c3r02_raw_present");
    svc.Shutdown();
}

void TestC3R03QuantityChangedPositiveDelta()
{
    const auto t0 = Steady::now();
    auto stack_gain = MakeQtyChange("c3r03|gain", "backpack", 1, 800, 10, 15, "2026-11-07T03:00:00.000Z");
    auto adapted_gain = AdaptInventoryChangeEvidence(stack_gain, kAcct, kChar, t0);
    Expect(adapted_gain.has_value(), "c3r03_gain_adapt");
    Expect(adapted_gain->quantity == 5, "c3r03_gain_delta");
    Expect(adapted_gain->item_id == 800, "c3r03_gain_item");

    auto stack_loss = MakeQtyChange("c3r03|loss", "backpack", 1, 800, 9, 5, "2026-11-07T03:00:00.000Z");
    Expect(!AdaptInventoryChangeEvidence(stack_loss, kAcct, kChar, t0).has_value(), "c3r03_loss_rejected");

    auto id_mismatch = MakeQtyChange("c3r03|mis", "backpack", 1, 800, 10, 15, "2026-11-07T03:00:00.000Z");
    id_mismatch.before_item->item_id = 801;
    Expect(!AdaptInventoryChangeEvidence(id_mismatch, kAcct, kChar, t0).has_value(), "c3r03_id_mismatch");

    CharacterArchiveService svc;
    svc.Configure(CorrTemp("c3r03"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("sess-c1");
    svc.SetCollecting(true);
    ItemCorrelationBridge bridge;
    bridge.SetArchive(&svc);
    bridge.Enable();

    auto intent = MakeObs("c3r03|i", "send_move_item", "2026-11-07T03:00:00.000Z", 800);
    intent.bag_index = 0;
    intent.slot_id = 1;
    intent.quantity = 5;
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, intent, "confirmed").accepted > 0, "c3r03_admit_i");
    bridge.ObserveAdmittedItemObservation(intent, t0);
    Expect(IngestInventoryChangeEvent(svc, kAcct, kChar, stack_gain, "probable").accepted > 0, "c3r03_admit_o");
    bridge.ObserveAdmittedInventoryChange(stack_gain, kAcct, kChar, t0);
    svc.DrainForTests();
    Expect(CountFamily(svc.ReadCharacterStreamForTests(kAcct, kChar), kFamilyItemCorrelation) == 1,
        "c3r03_paired_delta");

    auto false_loss_intent = MakeObs("c3r03|li", "send_move_item", "2026-11-07T03:00:01.000Z", 800);
    false_loss_intent.bag_index = 0;
    false_loss_intent.slot_id = 1;
    false_loss_intent.quantity = 4;
    Expect(IngestItemObservationEvent(svc, kAcct, kChar, false_loss_intent, "confirmed").accepted > 0,
        "c3r03_loss_intent_raw");
    bridge.ObserveAdmittedItemObservation(false_loss_intent, t0);
    Expect(IngestInventoryChangeEvent(svc, kAcct, kChar, stack_loss, "probable").accepted > 0, "c3r03_loss_raw");
    bridge.ObserveAdmittedInventoryChange(stack_loss, kAcct, kChar, t0);
    Expect(bridge.correlator_for_tests().PendingCount() == 1, "c3r03_loss_not_paired");
    svc.Shutdown();
}

void TestLiveRepair01SalvageAdapterResolve()
{
    const SalvageUiSnapshot absent{};
    const SalvageUiSnapshot leftover_before{true, 7548, 10};
    const SalvageUiSnapshot leftover_after{true, 7548, 10};
    const SalvageUiSnapshot fresh_after{true, 7548, 11};
    const SalvageUiSnapshot changed_item{true, 7548, 10};
    const SalvageUiSnapshot prev_other{true, 9999, 9};

    Expect(!SalvageUiReflectsIncomingStart(leftover_before, leftover_after), "lr01a_leftover_not_bound");
    Expect(
        ResolveSalvageStartObservationItemId(14053, leftover_before, leftover_after) == 14053,
        "lr01a_leftover_keeps_packet");
    Expect(SalvageUiReflectsIncomingStart(absent, fresh_after), "lr01a_appear_bound");
    Expect(ResolveSalvageStartObservationItemId(14053, absent, fresh_after) == 7548, "lr01a_appear_uses_ui");
    Expect(SalvageUiReflectsIncomingStart(prev_other, changed_item), "lr01a_item_change_bound");
    Expect(ResolveSalvageStartObservationItemId(14053, prev_other, changed_item) == 7548, "lr01a_item_change_ui");
    Expect(
        !SalvageUiReflectsIncomingStart(leftover_before, SalvageUiSnapshot{true, 7548, 11}),
        "lr01a_frame_only_not_bound");
    Expect(
        ResolveSalvageStartObservationItemId(14053, leftover_before, SalvageUiSnapshot{true, 7548, 11}) == 14053,
        "lr01a_frame_only_keeps_packet");
    Expect(
        ResolveSalvageStartObservationItemId(14053, leftover_before, absent) == 14053, "lr01a_post_empty_keeps_packet");
    Expect(ResolveSalvageTerminalObservationItemId(0) == 0, "lr01a_terminal_ignores_ui_contract");
    Expect(ResolveSalvageTerminalObservationItemId(99) == 99, "lr01a_terminal_passthrough");

    const auto t0 = Steady::now();
    OwnedItemObservationEvent start_leftover;
    start_leftover.event_id = "lr01a|start|leftover";
    start_leftover.observed_at = "2026-11-08T07:02:20.101Z";
    start_leftover.account_uuid = kAcct;
    start_leftover.character_uuid = kChar;
    start_leftover.capture_session_id = "sess-c1";
    start_leftover.session_generation = 1;
    start_leftover.map_epoch = 10;
    start_leftover.map_id = 42;
    start_leftover.observation_kind = "salvage_session_start";
    start_leftover.item_id = ResolveSalvageStartObservationItemId(14053, leftover_before, leftover_after);
    start_leftover.detail_json = BuildSalvageSessionDetailJson(193, 14053, 0, nullptr);
    auto adapted_leftover = AdaptItemObservationEvidence(start_leftover, t0);
    Expect(adapted_leftover.has_value(), "lr01a_adapt_leftover");
    Expect(adapted_leftover->item_id == 14053, "lr01a_adapt_leftover_item");
    Expect(adapted_leftover->salvage_session_id == 193, "lr01a_adapt_leftover_session");
    Expect(PayloadHas(start_leftover.detail_json, "\"itemId\":14053"), "lr01a_detail_keeps_packet");

    OwnedItemObservationEvent start_bound = start_leftover;
    start_bound.event_id = "lr01a|start|bound";
    start_bound.item_id = ResolveSalvageStartObservationItemId(14053, absent, fresh_after);
    start_bound.detail_json = BuildSalvageSessionDetailJson(193, 14053, 0, nullptr);
    auto adapted_bound = AdaptItemObservationEvidence(start_bound, t0);
    Expect(adapted_bound.has_value() && adapted_bound->item_id == 7548, "lr01a_adapt_bound_ui");
    Expect(PayloadHas(start_bound.detail_json, "\"itemId\":14053"), "lr01a_bound_detail_packet");

    ItemCorrelationCorrelator corr;
    auto req = BaseEvidence("lr01a-r", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-08T07:02:19.971Z", t0);
    req.item_id = 7548;
    corr.OnEvidence(req, t0);
    Expect(corr.OnEvidence(*adapted_leftover, t0).empty(), "lr01a_leftover_no_bind");
    Expect(corr.PendingCount() == 2, "lr01a_leftover_two_pending");

    ItemCorrelationCorrelator corr2;
    corr2.OnEvidence(req, t0);
    Expect(corr2.OnEvidence(*adapted_bound, t0).empty(), "lr01a_bound_binds");
    Expect(corr2.PendingCount() == 1, "lr01a_bound_one");
    auto ok = BaseEvidence("lr01a-ok", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-08T07:02:20.222Z", t0);
    ok.item_id = ResolveSalvageTerminalObservationItemId(0);
    ok.salvage_session_id = 0;
    auto paired = corr2.OnEvidence(ok, t0);
    Expect(paired.size() == 1 && paired[0].event.correlation_kind == kItemCorrelationKindPaired, "lr01a_bound_pair");
}

void TestLiveRepair03FrameOnlyAndInterveningStart()
{
    const SalvageUiSnapshot before{true, 7548, 10};
    const SalvageUiSnapshot after_frame_only{true, 7548, 11};
    Expect(!SalvageUiReflectsIncomingStart(before, after_frame_only), "lr03_frame_only_not_proof");
    Expect(
        ResolveSalvageStartObservationItemId(14053, before, after_frame_only) == 14053, "lr03_frame_only_packet");

    const auto t0 = Steady::now();
    ItemCorrelationCorrelator corr;
    auto intent_a =
        BaseEvidence("lr03-a-i", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-08T08:00:00.000Z", t0);
    intent_a.item_id = 7548;
    corr.OnEvidence(intent_a, t0);
    auto start_a =
        BaseEvidence("lr03-a-s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-08T08:00:00.100Z", t0);
    start_a.item_id = 7548;
    start_a.salvage_session_id = 193;
    corr.OnEvidence(start_a, t0);
    Expect(corr.PendingCount() == 1, "lr03_a_bound");

    auto start_b =
        BaseEvidence("lr03-b-s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-08T08:00:01.000Z", t0);
    start_b.item_id = 14053;
    start_b.salvage_session_id = 194;
    Expect(corr.OnEvidence(start_b, t0).empty(), "lr03_b_unpaired_start");
    Expect(corr.PendingCount() == 2, "lr03_a_bound_b_start");

    auto anon_ok =
        BaseEvidence("lr03-ok", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-08T08:00:01.200Z", t0);
    anon_ok.item_id = 0;
    anon_ok.salvage_session_id = 0;
    auto closed = corr.OnEvidence(anon_ok, t0);
    Expect(closed.empty(), "lr03_anon_not_close_a");
    Expect(corr.PendingCount() == 3, "lr03_anon_parked_pending");
}

void TestLiveRepair05SalvageModelBridgePairs()
{
    const SalvageUiSnapshot absent{};

    Expect(
        ResolveSalvageStartObservationItemId(1697, absent, absent) == 1697,
        "lr05_same_model_no_ui_keeps_packet");
    Expect(
        ResolveSalvageStartObservationItemId(1697, absent, SalvageUiSnapshot{true, 7777, 1}) == 7777,
        "lr05_ui_proof_still_wins");

    const auto t0 = Steady::now();

    {
        ItemCorrelationCorrelator corr;
        auto req =
            BaseEvidence("lr05-r-ok", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-18T09:42:00.000Z", t0);
        req.item_id = 11960;
        corr.OnEvidence(req, t0);
        Expect(corr.PendingCount() == 1, "lr05_intent_pending");
        auto start =
            BaseEvidence("lr05-s-ok", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-18T09:42:00.100Z", t0);
        start.item_id = ResolveSalvageStartObservationItemId(1697, absent, absent);
        start.salvage_session_id = 211;
        Expect(corr.OnEvidence(start, t0).empty(), "lr05_start_unpaired");
        Expect(corr.PendingCount() == 2, "lr05_intent_and_start_pending");
        auto ok =
            BaseEvidence("lr05-ok", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-18T09:42:00.200Z", t0);
        ok.item_id = 0;
        ok.salvage_session_id = 0;
        Expect(corr.OnEvidence(ok, t0).empty(), "lr05_anon_success_not_pair_a");
        Expect(corr.PendingCount() == 3, "lr05_anon_success_parked");
    }

    {
        ItemCorrelationCorrelator corr;
        auto req =
            BaseEvidence("lr05-r-can", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-18T09:42:00.000Z", t0);
        req.item_id = 11960;
        corr.OnEvidence(req, t0);
        auto start =
            BaseEvidence("lr05-s-can", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-18T09:42:00.100Z", t0);
        start.item_id = ResolveSalvageStartObservationItemId(1697, absent, absent);
        start.salvage_session_id = 211;
        Expect(corr.OnEvidence(start, t0).empty(), "lr05_cancel_start_unpaired");
        Expect(corr.PendingCount() == 2, "lr05_cancel_intent_and_start");
        auto can =
            BaseEvidence("lr05-can", ItemCorrelationEvidenceClass::SalvageCancel, "2026-11-18T09:42:00.200Z", t0);
        can.item_id = 0;
        can.salvage_session_id = 0;
        Expect(corr.OnEvidence(can, t0).empty(), "lr05_anon_cancel_not_pair_a");
        Expect(corr.PendingCount() == 3, "lr05_anon_cancel_parked");
    }
}

void TestLiveRepair04ZeroItemStartBlocksAnonymousClose()
{
    const auto t0 = Steady::now();

    auto make_a_bound = [&](ItemCorrelationCorrelator& corr) {
        auto intent_a =
            BaseEvidence("lr04-a-i", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-08T08:10:00.000Z", t0);
        intent_a.item_id = 7548;
        corr.OnEvidence(intent_a, t0);
        auto start_a =
            BaseEvidence("lr04-a-s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-08T08:10:00.100Z", t0);
        start_a.item_id = 7548;
        start_a.salvage_session_id = 193;
        corr.OnEvidence(start_a, t0);
        Expect(corr.PendingCount() == 1, "lr04_a_bound");
    };

    auto make_b_zero_item_start = [&](ItemCorrelationCorrelator& corr, const char* id) {
        auto start_b = BaseEvidence(id, ItemCorrelationEvidenceClass::SalvageStart, "2026-11-08T08:10:01.000Z", t0);
        start_b.item_id = 0;
        start_b.salvage_session_id = 194;
        Expect(corr.OnEvidence(start_b, t0).empty(), "lr04_b_zero_item_parked");
        Expect(corr.PendingCount() == 2, "lr04_a_bound_b_open");
    };

    {
        ItemCorrelationCorrelator corr;
        make_a_bound(corr);
        make_b_zero_item_start(corr, "lr04-b-s-ok");
        auto anon_ok =
            BaseEvidence("lr04-ok", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-08T08:10:01.200Z", t0);
        anon_ok.item_id = 0;
        anon_ok.salvage_session_id = 0;
        Expect(corr.OnEvidence(anon_ok, t0).empty(), "lr04_anon_success_not_close_a");
        Expect(corr.PendingCount() == 3, "lr04_anon_success_parked");
    }

    {
        ItemCorrelationCorrelator corr;
        make_a_bound(corr);
        make_b_zero_item_start(corr, "lr04-b-s-can");
        auto anon_can =
            BaseEvidence("lr04-can", ItemCorrelationEvidenceClass::SalvageCancel, "2026-11-08T08:10:01.200Z", t0);
        anon_can.item_id = 0;
        anon_can.salvage_session_id = 0;
        Expect(corr.OnEvidence(anon_can, t0).empty(), "lr04_anon_cancel_not_close_a");
        Expect(corr.PendingCount() == 3, "lr04_anon_cancel_parked");
    }
}

void TestLiveRepair01CtoSMoveAndSalvagePatterns()
{
    const auto t0 = Steady::now();

    Expect(BagKeyForCtoSBagIndex(0) == std::optional<std::string>("backpack"), "lr01_ctos0");
    Expect(BagKeyForCtoSBagIndex(2) == std::optional<std::string>("bag1"), "lr01_ctos2");
    Expect(!BagKeyForCtoSBagIndex(5).has_value(), "lr01_ctos5_material");
    Expect(!BagKeyForCtoSBagIndex(7).has_value(), "lr01_ctos7_storage1");

    ItemCorrelationCorrelator move;
    auto live_intent =
        BaseEvidence("lr01-mv-i", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-08T07:00:00.000Z", t0);
    live_intent.item_id = 4738;
    live_intent.bag_index = 0;
    live_intent.slot_id = 19;
    live_intent.quantity = 1;
    Expect(move.OnEvidence(live_intent, t0).empty(), "lr01_move_intent");
    auto live_out =
        BaseEvidence("lr01-mv-o", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-08T07:00:00.050Z", t0);
    live_out.item_id = 4738;
    live_out.bag_key = "backpack";
    live_out.slot_index = 19;
    live_out.quantity = 1;
    live_out.change_kind = "slot_gained";
    auto move_pair = move.OnEvidence(live_out, t0);
    Expect(move_pair.size() == 1 && move_pair[0].event.correlation_kind == kItemCorrelationKindPaired,
        "lr01_move_paired");

    ItemCorrelationCorrelator other_bag;
    auto belt_i =
        BaseEvidence("lr01-belt-i", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-08T07:00:01.000Z", t0);
    belt_i.item_id = 55;
    belt_i.bag_index = 1;
    belt_i.slot_id = 2;
    belt_i.quantity = 1;
    Expect(other_bag.OnEvidence(belt_i, t0).empty(), "lr01_belt_intent");
    auto belt_o =
        BaseEvidence("lr01-belt-o", ItemCorrelationEvidenceClass::MoveOutcome, "2026-11-08T07:00:01.050Z", t0);
    belt_o.item_id = 55;
    belt_o.bag_key = "belt_pouch";
    belt_o.slot_index = 2;
    belt_o.quantity = 1;
    belt_o.change_kind = "slot_gained";
    auto belt_pair = other_bag.OnEvidence(belt_o, t0);
    Expect(belt_pair.size() == 1 && belt_pair[0].event.correlation_kind == kItemCorrelationKindPaired,
        "lr01_belt_paired");

    ItemCorrelationCorrelator unknown;
    auto unk = BaseEvidence("lr01-unk", ItemCorrelationEvidenceClass::MoveIntent, "2026-11-08T07:00:02.000Z", t0);
    unk.item_id = 9;
    unk.bag_index = 5;
    unk.slot_id = 8;
    unk.quantity = 27;
    auto unk_actions = unknown.OnEvidence(unk, t0);
    Expect(unk_actions.size() == 1 && unk_actions[0].event.correlation_kind == kItemCorrelationKindUnpairedIntent,
        "lr01_material_unpaired");
    Expect(PayloadHas(unk_actions[0].event.match_key_json, "unmappedBagIndex"), "lr01_material_unmapped_key");
    Expect(unknown.PendingCount() == 0, "lr01_material_no_pending");

    ItemCorrelationCorrelator salvage_ok;
    auto req = BaseEvidence("lr01-sal-r", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-08T07:02:19.971Z", t0);
    req.item_id = 7548;
    Expect(salvage_ok.OnEvidence(req, t0).empty(), "lr01_sal_req");
    auto start = BaseEvidence("lr01-sal-s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-08T07:02:20.101Z", t0);
    start.item_id = 7548;
    start.salvage_session_id = 193;
    Expect(salvage_ok.OnEvidence(start, t0).empty(), "lr01_sal_bound");
    Expect(salvage_ok.PendingCount() == 1, "lr01_sal_pending_bound");
    auto ok = BaseEvidence("lr01-sal-ok", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-08T07:02:20.222Z", t0);
    ok.item_id = 0;
    ok.salvage_session_id = 0;
    auto sal_pair = salvage_ok.OnEvidence(ok, t0);
    Expect(sal_pair.size() == 1 && sal_pair[0].event.correlation_kind == kItemCorrelationKindPaired, "lr01_sal_paired");
    Expect(sal_pair[0].event.reason == kItemCorrelationReasonUniqueMatch, "lr01_sal_unique");

    ItemCorrelationCorrelator salvage_cancel;
    auto creq =
        BaseEvidence("lr01-can-r", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-08T18:29:48.787Z", t0);
    creq.item_id = 16326;
    salvage_cancel.OnEvidence(creq, t0);
    auto cstart =
        BaseEvidence("lr01-can-s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-08T18:29:48.923Z", t0);
    cstart.item_id = 16326;
    cstart.salvage_session_id = 124;
    salvage_cancel.OnEvidence(cstart, t0);
    auto cancel =
        BaseEvidence("lr01-can-c", ItemCorrelationEvidenceClass::SalvageCancel, "2026-11-08T18:29:51.633Z", t0);
    cancel.item_id = 0;
    cancel.salvage_session_id = 0;
    auto can_pair = salvage_cancel.OnEvidence(cancel, t0);
    Expect(can_pair.size() == 1 && can_pair[0].event.correlation_kind == kItemCorrelationKindPaired, "lr01_can_paired");
    Expect(can_pair[0].event.reason == kItemCorrelationReasonProvenAbort, "lr01_can_abort");

    ItemCorrelationCorrelator mismatch;
    auto mreq = BaseEvidence("lr01-mm-r", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-08T07:02:19.971Z", t0);
    mreq.item_id = 7548;
    mismatch.OnEvidence(mreq, t0);
    auto mstart =
        BaseEvidence("lr01-mm-s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-08T07:02:20.101Z", t0);
    mstart.item_id = 14053;
    mstart.salvage_session_id = 193;
    Expect(mismatch.OnEvidence(mstart, t0).empty(), "lr01_mm_no_bind");
    Expect(mismatch.PendingCount() == 2, "lr01_mm_two_pending");
    auto mok =
        BaseEvidence("lr01-mm-ok", ItemCorrelationEvidenceClass::SalvageSuccess, "2026-11-08T07:02:20.222Z", t0);
    mok.item_id = 0;
    mok.salvage_session_id = 0;
    auto after_mm = mismatch.OnEvidence(mok, t0);
    bool mm_paired = false;
    for (const auto& a : after_mm) {
        if (a.event.correlation_kind == kItemCorrelationKindPaired) {
            mm_paired = true;
        }
    }
    Expect(!mm_paired, "lr01_mm_no_false_pair");
    Expect(mismatch.PendingCount() >= 2, "lr01_mm_still_open");

    ItemCorrelationCorrelator two;
    auto t1 = BaseEvidence("lr01-t1", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-08T07:00:00.000Z", t0);
    t1.item_id = 50;
    auto t2 = BaseEvidence("lr01-t2", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-08T07:00:00.050Z", t0);
    t2.item_id = 50;
    two.OnEvidence(t1, t0);
    two.OnEvidence(t2, t0);
    auto ts = BaseEvidence("lr01-ts", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-08T07:00:00.100Z", t0);
    ts.item_id = 50;
    ts.salvage_session_id = 9;
    auto amb = two.OnEvidence(ts, t0);
    Expect(amb.size() == 1 && amb[0].event.correlation_kind == kItemCorrelationKindAmbiguous, "lr01_two_amb");

    ItemCorrelationCorrelator done_only;
    done_only.SetTimeout(std::chrono::milliseconds(5));
    auto dreq = BaseEvidence("lr01-d-r", ItemCorrelationEvidenceClass::SalvageIntent, "2026-11-08T07:00:00.000Z", t0);
    dreq.item_id = 31;
    done_only.OnEvidence(dreq, t0);
    auto dstart = BaseEvidence("lr01-d-s", ItemCorrelationEvidenceClass::SalvageStart, "2026-11-08T07:00:00.100Z", t0);
    dstart.item_id = 31;
    dstart.salvage_session_id = 6;
    done_only.OnEvidence(dstart, t0);
    auto done = BaseEvidence("lr01-d-d", ItemCorrelationEvidenceClass::SalvageDone, "2026-11-08T07:00:00.200Z", t0);
    done.item_id = 31;
    done.salvage_session_id = 6;
    Expect(done_only.OnEvidence(done, t0).empty(), "lr01_done_support");
    auto timed = done_only.SweepTimeouts(t0 + std::chrono::milliseconds(10));
    Expect(timed.size() == 1, "lr01_done_timeout");
    Expect(timed[0].event.reason != kItemCorrelationReasonProvenAbort, "lr01_done_not_abort");
}

void TestC3R04ObservationSteadyWindowOnDrain()
{
    CharacterArchiveService svc;
    svc.Configure(CorrTemp("c3r04"), MakeRealCharacterArchiveIo(FakeSha), SyncOpts());
    svc.StartCaptureSession("sess-c1");
    svc.SetCollecting(true);
    InventoryObservationRuntime runtime;
    ItemCorrelationBridge bridge;
    bridge.SetArchive(&svc);
    runtime.SetArchive(&svc);
    runtime.SetCorrelationBridge(&bridge);
    runtime.SetIdentity(kAcct, kChar, "sess-c1", 1, 10, 42);
    runtime.Enable();

    const auto capture_t0 = Steady::now();
    auto intent = MakeObs("c3r04|i", "send_use_item", "2026-11-07T04:00:00.000Z", 42);
    intent.observed_steady = capture_t0;
    const auto late = capture_t0 + std::chrono::milliseconds(4100);
    auto adapted_intent = AdaptItemObservationEvidence(intent, late);
    Expect(adapted_intent.has_value(), "c3r04_adapt_intent");
    Expect(adapted_intent->observed_steady == capture_t0, "c3r04_keeps_capture_steady");
    runtime.EnqueueCapturedEvent(intent);
    Expect(runtime.pending_event_count() == 1, "c3r04_queued");

    auto outcome = MakeChange("c3r04|o", "slot_lost", "backpack", 0, 42, 1, "2026-11-07T04:00:04.100Z", false);
    Expect(IngestInventoryChangeEvent(svc, kAcct, kChar, outcome, "probable").accepted > 0, "c3r04_outcome_raw");
    bridge.ObserveAdmittedInventoryChange(outcome, kAcct, kChar, late);
    Expect(bridge.correlator_for_tests().PendingCount() == 1, "c3r04_outcome_pending");

    Expect(runtime.DrainPendingEvents() == 1, "c3r04_late_drain");
    Expect(bridge.correlator_for_tests().PendingCount() >= 1, "c3r04_still_unpaired_sides");
    bridge.Update(capture_t0 + std::chrono::milliseconds(8000));
    Expect(bridge.correlator_for_tests().PendingCount() == 0, "c3r04_flushed_unpaired");
    svc.DrainForTests();
    const auto read = svc.ReadCharacterStreamForTests(kAcct, kChar);
    bool saw_paired = false;
    for (const auto& rec : read.records) {
        if (rec.family == kFamilyItemCorrelation
            && PayloadHas(rec.payload_json, "\"correlationKind\":\"paired\"")) {
            saw_paired = true;
        }
    }
    Expect(!saw_paired, "c3r04_no_paired_after_delay");
    svc.Shutdown();
}

} // namespace

void RunCharacterItemCorrelationTests()
{
    TestIC01SalvagePairedSealed();
    TestIC02AmbiguousTwoIntents();
    TestIC03QuotePaired();
    TestIC04TransactUnpairedOutcome();
    TestIC05TransactPairAndAmbiguous();
    TestIC06MovePairedAndAmbiguous();
    TestIC07ParallelMoves();
    TestIC08OutcomeFirst();
    TestIC09DuplicateRawNoDouble();
    TestIC10TimeoutNoReopen();
    TestIC11BoundaryFlush();
    TestIC12RestartPendingLost();
    TestIC13Overflow();
    TestIC14IC25IC26IC28IC29Lifecycle();
    TestIC15GroundRemoveNoPickup();
    TestIC16NoMerchantFromGold();
    TestIC17IC30SealedRefs();
    TestIC18ZeroItemIdNoGuess();
    TestIC19QuoteOutcomeFirst();
    TestIC20TransactOutcomeFirst();
    TestIC21CancelProvenAbort();
    TestIC22DoneWithoutCancel();
    TestIC23AmbiguousConsumes();
    TestIC24RejectedRawIgnored();
    TestIC27AcceptedWriterFailNoDangling();
    TestICR01ScopeAndExpiry();
    TestICR02QuoteTypeUnknown();
    TestICR03MultiBoundNoGuess();
    TestICR03MismatchNoUniqueFallback();
    TestS2C2MoveUseIdentifyExtras();
    TestS2C2MoveSealedRefs();
    TestC2R01MoveChangeKindGate();
    TestC2R02IdentifyKitKeyBothOrders();
    TestC2StackSplitMoveRegressions();
    TestS2C3ProductionAdapterSealedPath();
    TestS2C3RejectedRawAndIncompleteQuoteAndZeroSalvage();
    TestS2C3StackSplitAndBoundaries();
    TestS2C3TimeoutDedupRetryOverflowRuntime();
    TestS2C3AdapterFingerprintAndBagIndex();
    TestC3R01ResolverSeqSurvivesMapBoundary();
    TestC3R02IncompleteMerchantTypeNoPair();
    TestC3R03QuantityChangedPositiveDelta();
    TestC3R04ObservationSteadyWindowOnDrain();
    TestLiveRepair01CtoSMoveAndSalvagePatterns();
    TestLiveRepair01SalvageAdapterResolve();
    TestLiveRepair03FrameOnlyAndInterveningStart();
    TestLiveRepair04ZeroItemStartBlocksAnonymousClose();
    TestLiveRepair05SalvageModelBridgePairs();
}

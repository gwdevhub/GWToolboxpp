#include <Modules/QuestProgressContractExporter.h>
#include <Modules/QuestProgressService.h>
#include <Modules/QuestSessionIdentity.h>

#include "test_assert.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

using namespace QuestProgress;
using namespace std::chrono_literals;

namespace {

std::filesystem::path MakeTempDir()
{
    wchar_t tmp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp);
    const auto base = std::filesystem::path(tmp) / L"gwtb_reward_completion_producer_tests";
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    static std::atomic<uint32_t> seq{0};
    const auto dir = base / std::to_string(GetCurrentProcessId())
        / (std::to_string(GetTickCount64()) + "_" + std::to_string(seq.fetch_add(1)));
    std::filesystem::create_directories(dir, ec);
    return dir;
}

const char* kAcct = "61756eac-1ed2-e311-9092-78e7d1936220";
const char* kChar = "0ce8c635-e41f-4d6b-bb68-4c390714107a";

SessionIdentity PersistentId()
{
    return MakeSessionIdentity(kAcct, kChar, "Elyndra Thalewyn", "Me", true);
}

QuestSnapshot MakeSnap(uint64_t rev, std::initializer_list<QuestSnapshotQuest> quests)
{
    QuestSnapshot s;
    s.revision = rev;
    s.loading = false;
    s.world_ready = true;
    s.quests = quests;
    return s;
}

QuestSnapshotQuest Q(uint32_t id, bool ready = false)
{
    QuestSnapshotQuest q;
    q.game_quest_id = id;
    q.in_log_completed = ready;
    return q;
}

std::chrono::system_clock::time_point Wall(int offset_sec)
{
    return std::chrono::system_clock::time_point(std::chrono::seconds(1'700'000'000 + offset_sec));
}

size_t CountCompletedEvents(const CharacterProgress& character, uint32_t quest_id)
{
    const auto it = character.quests.find(quest_id);
    if (it == character.quests.end()) {
        return 0;
    }
    size_t n = 0;
    for (const auto& e : it->second.history) {
        if (e.event_type == HistoryEventType::Completed
            && e.state == ProgressState::CompletedObserved) {
            ++n;
        }
    }
    return n;
}

void TestQr80NoReadyRewardAbsenceWithinWindow()
{
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(MakeTempDir());
    svc.BindIdentity(PersistentId());
    auto t0 = std::chrono::steady_clock::now();

    svc.IngestSnapshot(MakeSnap(1, {Q(80)}), Wall(100), t0);
    EvidenceStamp reward;
    reward.game_quest_id = 80;
    reward.kind = EvidenceKind::Reward;
    reward.steady_at = t0 + 5ms;
    svc.IngestEvidence({reward});
    svc.IngestSnapshot(MakeSnap(2, {}), Wall(101), t0 + 20ms);

    const auto& q = svc.character_progress().quests.at(80);
    Expect(q.state == ProgressState::CompletedObserved, "qr80_completed");
    Expect(q.confidence == Confidence::Probable, "qr80_probable");
    Expect(CountCompletedEvents(svc.character_progress(), 80) == 1, "qr80_one_completed");

    svc.IngestSnapshot(MakeSnap(3, {}), Wall(102), t0 + 40ms);
    Expect(CountCompletedEvents(svc.character_progress(), 80) == 1, "qr80_no_dup_on_rereduce");

    AccountProgressStore store = svc.account_store();
    const auto key = std::string(kAcct) + "/" + kChar;
    auto cit = store.characters.find(key);
    if (cit != store.characters.end()) {
        cit->second.quests = svc.character_progress().quests;
    }
    ContractExportOptions opts;
    opts.exported_at_utc = "2026-11-22T01:00:00.000Z";
    opts.producer_version = "producer-test";
    const auto a = ExportAccountStoreToContractV1(store, opts);
    const auto b = ExportAccountStoreToContractV1(store, opts);
    Expect(a.status == ContractExportStatus::Ok && b.status == ContractExportStatus::Ok, "qr80_export_ok");
    Expect(CountCompletedEvents(svc.character_progress(), 80) == 1, "qr80_export_no_dup");
}

void TestQr84SameTickRewardAndAbsence()
{
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(MakeTempDir());
    svc.BindIdentity(PersistentId());
    auto t0 = std::chrono::steady_clock::now();

    svc.IngestSnapshot(MakeSnap(1, {Q(84, true)}), Wall(200), t0);
    Expect(svc.character_progress().quests.at(84).state == ProgressState::ReadyForReward, "qr84_ready");

    EvidenceStamp reward;
    reward.game_quest_id = 84;
    reward.kind = EvidenceKind::Reward;
    reward.steady_at = t0 + 10ms;
    svc.IngestEvidence({reward});
    svc.IngestSnapshot(MakeSnap(2, {}), Wall(201), t0 + 20ms);

    const auto& q = svc.character_progress().quests.at(84);
    Expect(q.state == ProgressState::CompletedObserved, "qr84_completed");
    Expect(q.confidence == Confidence::Probable, "qr84_probable");
    Expect(CountCompletedEvents(svc.character_progress(), 84) == 1, "qr84_one_completed_event");
}

void TestQr71RewardThenAbsenceBeyondWindowUncertain()
{
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(MakeTempDir());
    svc.BindIdentity(PersistentId());
    auto t0 = std::chrono::steady_clock::now();

    svc.IngestSnapshot(MakeSnap(1, {Q(71, true)}), Wall(300), t0);
    EvidenceStamp reward;
    reward.game_quest_id = 71;
    reward.kind = EvidenceKind::Reward;
    reward.steady_at = t0 + 1s;
    svc.IngestEvidence({reward});

    svc.Tick(t0 + 10s, Wall(310));
    svc.IngestSnapshot(MakeSnap(2, {}), Wall(400), t0 + 6min);

    const auto& q = svc.character_progress().quests.at(71);
    Expect(q.state == ProgressState::Unknown, "qr71_late_unknown");
    Expect(q.confidence == Confidence::Uncertain, "qr71_late_uncertain");
    Expect(CountCompletedEvents(svc.character_progress(), 71) == 0, "qr71_zero_completed");
}

void TestRewardSignalDoesNotRefreshAcrossSnapshots()
{
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(MakeTempDir());
    svc.BindIdentity(PersistentId());
    auto t0 = std::chrono::steady_clock::now();

    svc.IngestSnapshot(MakeSnap(1, {Q(46)}), Wall(400), t0);
    EvidenceStamp reward;
    reward.game_quest_id = 46;
    reward.kind = EvidenceKind::Reward;
    reward.steady_at = t0 + 1s;
    svc.IngestEvidence({reward});

    svc.IngestSnapshot(MakeSnap(2, {Q(46)}), Wall(401), t0 + 2s);
    Expect(svc.character_progress().quests.at(46).state != ProgressState::CompletedObserved,
        "refresh_still_present_no_complete_without_ready");
    Expect(CountCompletedEvents(svc.character_progress(), 46) == 0, "refresh_zero_while_present");

    svc.IngestSnapshot(MakeSnap(3, {Q(46)}), Wall(402), t0 + 3s);
    svc.Tick(t0 + 10s, Wall(410));
    svc.IngestSnapshot(MakeSnap(4, {Q(46)}), Wall(411), t0 + 11s);
    Expect(CountCompletedEvents(svc.character_progress(), 46) == 0, "refresh_zero_after_expiry");

    svc.IngestSnapshot(MakeSnap(5, {}), Wall(500), t0 + 6min);
    Expect(svc.character_progress().quests.at(46).state == ProgressState::Unknown, "refresh_late_absence_unknown");
    Expect(CountCompletedEvents(svc.character_progress(), 46) == 0, "refresh_late_zero_complete");
}

void TestQr62EnquireNoCompletionThenTurnIn()
{
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(MakeTempDir());
    svc.BindIdentity(PersistentId());
    auto t0 = std::chrono::steady_clock::now();

    svc.IngestSnapshot(MakeSnap(1, {Q(62, true)}), Wall(500), t0);
    EvidenceStamp enquire;
    enquire.game_quest_id = 62;
    enquire.kind = EvidenceKind::EnquireReward;
    enquire.steady_at = t0 + 1s;
    svc.IngestEvidence({enquire});
    svc.IngestSnapshot(MakeSnap(2, {Q(62, true)}), Wall(501), t0 + 2s);
    Expect(svc.character_progress().quests.at(62).state == ProgressState::ReadyForReward, "qr62_close_still_ready");
    Expect(CountCompletedEvents(svc.character_progress(), 62) == 0, "qr62_close_zero_complete");

    EvidenceStamp reward;
    reward.game_quest_id = 62;
    reward.kind = EvidenceKind::Reward;
    reward.steady_at = t0 + 3s;
    svc.IngestEvidence({reward});
    svc.IngestSnapshot(MakeSnap(3, {}), Wall(502), t0 + 4s);
    Expect(svc.character_progress().quests.at(62).state == ProgressState::CompletedObserved, "qr62_turnin_complete");
    Expect(CountCompletedEvents(svc.character_progress(), 62) == 1, "qr62_turnin_exactly_one");
}

void TestQr41AbandonZeroCompletion()
{
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(MakeTempDir());
    svc.BindIdentity(PersistentId());
    auto t0 = std::chrono::steady_clock::now();

    svc.IngestSnapshot(MakeSnap(1, {Q(41)}), Wall(600), t0);
    EvidenceStamp abandon;
    abandon.game_quest_id = 41;
    abandon.kind = EvidenceKind::Abandon;
    abandon.steady_at = t0 + 5ms;
    svc.IngestEvidence({abandon});
    svc.IngestSnapshot(MakeSnap(2, {}), Wall(601), t0 + 10ms);

    const auto& q = svc.character_progress().quests.at(41);
    Expect(q.state == ProgressState::AbandonedObserved, "qr41_abandoned");
    Expect(CountCompletedEvents(svc.character_progress(), q.game_quest_id) == 0, "qr41_zero_completed");
}

void TestAbsenceAloneStillUnknown()
{
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(MakeTempDir());
    svc.BindIdentity(PersistentId());
    auto t0 = std::chrono::steady_clock::now();

    svc.IngestSnapshot(MakeSnap(1, {Q(54)}), Wall(700), t0);
    svc.IngestSnapshot(MakeSnap(2, {}), Wall(701), t0 + 20ms);
    Expect(svc.character_progress().quests.at(54).state == ProgressState::Unknown, "absence_alone_unknown");
    Expect(CountCompletedEvents(svc.character_progress(), 54) == 0, "absence_alone_zero_complete");
}

void TestLoadingDoesNotCountAsAbsence()
{
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(MakeTempDir());
    svc.BindIdentity(PersistentId());
    auto t0 = std::chrono::steady_clock::now();

    svc.IngestSnapshot(MakeSnap(1, {Q(84, true)}), Wall(800), t0);
    EvidenceStamp reward;
    reward.game_quest_id = 84;
    reward.kind = EvidenceKind::Reward;
    reward.steady_at = t0 + 5ms;
    svc.IngestEvidence({reward});

    QuestSnapshot loading = MakeSnap(2, {});
    loading.loading = true;
    loading.world_ready = false;
    svc.IngestSnapshot(loading, Wall(801), t0 + 10ms);
    Expect(svc.character_progress().quests.at(84).state == ProgressState::ReadyForReward, "loading_no_complete");
    Expect(CountCompletedEvents(svc.character_progress(), 84) == 0, "loading_zero");

    svc.IngestSnapshot(MakeSnap(3, {}), Wall(802), t0 + 20ms);
    Expect(svc.character_progress().quests.at(84).state == ProgressState::CompletedObserved, "after_loading_complete");
    Expect(CountCompletedEvents(svc.character_progress(), 84) == 1, "loading_exactly_one");
}

void TestSessionSwitchDoesNotSynthesizeCompletion()
{
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(MakeTempDir());
    auto id_a = PersistentId();
    auto id_b = MakeSessionIdentity(kAcct, "82419cbf-6a88-4a2d-bfdf-964830e0de5d", "Other", "W", false);
    svc.BindIdentity(id_a);
    auto t0 = std::chrono::steady_clock::now();

    svc.IngestSnapshot(MakeSnap(1, {Q(71, true)}), Wall(900), t0);
    EvidenceStamp reward;
    reward.game_quest_id = 71;
    reward.kind = EvidenceKind::Reward;
    reward.steady_at = t0 + 5ms;
    svc.IngestEvidence({reward});

    svc.BindIdentity(id_b);
    svc.IngestSnapshot(MakeSnap(10, {Q(1)}), Wall(910), t0 + 20ms);
    Expect(svc.character_progress().quests.count(71) == 0, "switch_active_has_no_71");

    const auto key = std::string(kAcct) + "/" + kChar;
    const auto cit = svc.account_store().characters.find(key);
    Expect(cit != svc.account_store().characters.end(), "switch_a_persisted");
    if (cit != svc.account_store().characters.end()) {
        const auto it = cit->second.quests.find(71);
        Expect(it != cit->second.quests.end(), "switch_a_has_71");
        if (it != cit->second.quests.end()) {
            Expect(it->second.state != ProgressState::CompletedObserved, "switch_no_synthesize_complete");
        }
    }
}

void TestMixedAbandonDoesNotCompleteSiblingRewardOnSwitch()
{
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(MakeTempDir());
    auto id_a = PersistentId();
    auto id_b = MakeSessionIdentity(kAcct, "82419cbf-6a88-4a2d-bfdf-964830e0de5d", "Other", "W", false);
    svc.BindIdentity(id_a);
    auto t0 = std::chrono::steady_clock::now();

    svc.IngestSnapshot(MakeSnap(1, {Q(84, true), Q(41)}), Wall(940), t0);
    Expect(svc.character_progress().quests.at(84).state == ProgressState::ReadyForReward, "mix_a_ready");

    EvidenceStamp reward;
    reward.game_quest_id = 84;
    reward.kind = EvidenceKind::Reward;
    reward.steady_at = t0 + 5ms;
    EvidenceStamp abandon;
    abandon.game_quest_id = 41;
    abandon.kind = EvidenceKind::Abandon;
    abandon.steady_at = t0 + 6ms;
    svc.IngestEvidence({reward, abandon});

    svc.BindIdentity(id_b);
    svc.IngestSnapshot(MakeSnap(10, {Q(1)}), Wall(950), t0 + 30ms);

    const auto key = std::string(kAcct) + "/" + kChar;
    const auto cit = svc.account_store().characters.find(key);
    Expect(cit != svc.account_store().characters.end(), "mix_a_persisted");
    if (cit != svc.account_store().characters.end()) {
        const auto it84 = cit->second.quests.find(84);
        const auto it41 = cit->second.quests.find(41);
        Expect(it84 != cit->second.quests.end(), "mix_a_has_84");
        Expect(it41 != cit->second.quests.end(), "mix_a_has_41");
        if (it84 != cit->second.quests.end()) {
            Expect(it84->second.state != ProgressState::CompletedObserved, "mix_a_84_no_complete");
            size_t completed = 0;
            for (const auto& e : it84->second.history) {
                if (e.event_type == HistoryEventType::Completed
                    && e.state == ProgressState::CompletedObserved) {
                    ++completed;
                }
            }
            Expect(completed == 0, "mix_a_84_zero_completed");
        }
        if (it41 != cit->second.quests.end()) {
            Expect(it41->second.state == ProgressState::AbandonedObserved, "mix_a_41_abandoned");
        }
    }
}

void TestUnknownThenRewardThenSwitchNoCompletion()
{
    QuestProgressService svc;
    svc.Initialize();
    svc.SetStoreDirectory(MakeTempDir());
    auto id_a = PersistentId();
    auto id_b = MakeSessionIdentity(kAcct, "82419cbf-6a88-4a2d-bfdf-964830e0de5d", "Other", "W", false);
    svc.BindIdentity(id_a);
    auto t0 = std::chrono::steady_clock::now();

    svc.IngestSnapshot(MakeSnap(1, {Q(80)}), Wall(920), t0);
    svc.IngestSnapshot(MakeSnap(2, {}), Wall(921), t0 + 10ms);
    Expect(svc.character_progress().quests.at(80).state == ProgressState::Unknown, "unk_switch_pre_unknown");
    Expect(CountCompletedEvents(svc.character_progress(), 80) == 0, "unk_switch_pre_zero");

    EvidenceStamp reward;
    reward.game_quest_id = 80;
    reward.kind = EvidenceKind::Reward;
    reward.steady_at = t0 + 20ms;
    svc.IngestEvidence({reward});

    svc.BindIdentity(id_b);
    svc.IngestSnapshot(MakeSnap(10, {Q(1)}), Wall(930), t0 + 40ms);

    const auto key = std::string(kAcct) + "/" + kChar;
    const auto cit = svc.account_store().characters.find(key);
    Expect(cit != svc.account_store().characters.end(), "unk_switch_a_persisted");
    if (cit != svc.account_store().characters.end()) {
        const auto it = cit->second.quests.find(80);
        Expect(it != cit->second.quests.end(), "unk_switch_a_has_80");
        if (it != cit->second.quests.end()) {
            Expect(it->second.state == ProgressState::Unknown, "unk_switch_a_still_unknown");
            size_t completed = 0;
            for (const auto& e : it->second.history) {
                if (e.event_type == HistoryEventType::Completed
                    && e.state == ProgressState::CompletedObserved) {
                    ++completed;
                }
            }
            Expect(completed == 0, "unk_switch_a_zero_completed");
        }
    }
}

} // namespace

void RunRewardCompletionProducerTests()
{
    TestQr80NoReadyRewardAbsenceWithinWindow();
    TestQr84SameTickRewardAndAbsence();
    TestQr71RewardThenAbsenceBeyondWindowUncertain();
    TestRewardSignalDoesNotRefreshAcrossSnapshots();
    TestQr62EnquireNoCompletionThenTurnIn();
    TestQr41AbandonZeroCompletion();
    TestAbsenceAloneStillUnknown();
    TestLoadingDoesNotCountAsAbsence();
    TestSessionSwitchDoesNotSynthesizeCompletion();
    TestMixedAbandonDoesNotCompleteSiblingRewardOnSwitch();
    TestUnknownThenRewardThenSwitchNoCompletion();
}

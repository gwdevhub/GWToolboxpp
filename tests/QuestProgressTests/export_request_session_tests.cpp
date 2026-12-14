#include <Modules/QuestProgressExportPolicy.h>

#include "test_assert.h"

#include <functional>
#include <latch>
#include <string>
#include <thread>

using namespace QuestProgress;

namespace {

struct Driver {
    QuestProgressExportSession session;
    int exports = 0;

    Driver()
    {
        session.SetDesiredEnabled(true);
    }

    ExportFrameSignals Ready(const char* account, const char* character) const
    {
        ExportFrameSignals signals;
        signals.module_ready = true;
        signals.observation_active = true;
        signals.snapshot_present = true;
        signals.snapshot_world_ready = true;
        signals.snapshot_loading = false;
        signals.sampled_persistent = true;
        signals.sampled_account = account;
        signals.sampled_character = character;
        return signals;
    }

    ExportFrameResult Frame(
        const ExportFrameSignals& signals, const std::function<void()>& before_commit = {})
    {
        return session.ProcessExportFrame(
            signals, [&](const ContractExportRequest&) { ++exports; }, before_commit);
    }

    void Settle(const char* account, const char* character)
    {
        Frame(Ready(account, character));
        Frame(Ready(account, character));
    }
};

void TestT01ReadySameSessionExportsOnce()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    const auto ui = driver.session.AcquireUiState();
    Expect(ui->export_allowed, "t01_ui_ready");
    driver.session.EnqueueFromUiSnapshot(*ui);
    Expect(driver.exports == 0, "t01_click_does_not_export");
    const auto result = driver.Frame(driver.Ready("acct-a", "char-a"));
    Expect(result.outcome == ExportRequestOutcome::Executed, "t01_executed");
    Expect(result.execute_export, "t01_execute_flag");
    Expect(driver.exports == 1, "t01_one_export");
    Expect(result.request.account_key == "acct-a", "t01_account");
    Expect(result.request.character_key == "char-a", "t01_character");
    Expect(result.request.session_generation == ui->session_generation, "t01_session");
}

void TestT02LogoutBeforeDecision()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    driver.session.EnqueueFromUiSnapshot(*driver.session.AcquireUiState());
    auto signals = driver.Ready("acct-a", "char-a");
    signals.logout = true;
    const auto result = driver.Frame(signals);
    Expect(result.outcome == ExportRequestOutcome::Logout, "t02_logout");
    Expect(driver.exports == 0, "t02_no_export");
    Expect(!driver.session.has_pending_request(), "t02_consumed");
}

void TestT03AccountMismatch()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    driver.session.EnqueueFromUiSnapshot(*driver.session.AcquireUiState());
    const auto result = driver.Frame(driver.Ready("acct-b", "char-a"));
    Expect(result.outcome == ExportRequestOutcome::AccountMismatch, "t03_account");
    Expect(driver.exports == 0, "t03_no_export");
    Expect(!driver.session.has_pending_request(), "t03_consumed");
}

void TestT04CharacterMismatch()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    driver.session.EnqueueFromUiSnapshot(*driver.session.AcquireUiState());
    const auto result = driver.Frame(driver.Ready("acct-a", "char-b"));
    Expect(result.outcome == ExportRequestOutcome::CharacterMismatch, "t04_character");
    Expect(driver.exports == 0, "t04_no_export");
}

void TestT05ReloginDoesNotReviveRequest()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    const auto stamped = *driver.session.AcquireUiState();
    driver.session.EnqueueFromUiSnapshot(stamped);
    auto logout = driver.Ready("acct-a", "char-a");
    logout.logout = true;
    Expect(driver.Frame(logout).outcome == ExportRequestOutcome::Logout, "t05_logout_first");
    Expect(driver.exports == 0, "t05_logout_no_export");
    driver.Frame(driver.Ready("acct-a", "char-a"));
    Expect(driver.exports == 0, "t05_relogin_no_export");
    Expect(driver.session.session_generation() != stamped.session_generation, "t05_new_session");
    ContractExportRequest stale;
    stale.account_key = stamped.account_key;
    stale.character_key = stamped.character_key;
    stale.session_generation = stamped.session_generation;
    stale.ui_epoch = stamped.ui_epoch;
    driver.session.EnqueueExportRequest(stale);
    const auto rejected = driver.Frame(driver.Ready("acct-a", "char-a"));
    Expect(rejected.outcome == ExportRequestOutcome::SessionMismatch, "t05_session_mismatch");
    Expect(driver.exports == 0, "t05_stale_no_export");
}

void TestT06ReturnToSameCharacterKeepsOldRequestDead()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    const auto stamped = *driver.session.AcquireUiState();
    driver.session.EnqueueFromUiSnapshot(stamped);
    Expect(driver.Frame(driver.Ready("acct-a", "char-b")).outcome == ExportRequestOutcome::CharacterMismatch,
        "t06_to_b");
    Expect(driver.exports == 0, "t06_b_no_export");
    driver.Frame(driver.Ready("acct-a", "char-a"));
    Expect(driver.exports == 0, "t06_back_to_a_no_export");
    ContractExportRequest stale;
    stale.account_key = stamped.account_key;
    stale.character_key = stamped.character_key;
    stale.session_generation = stamped.session_generation;
    driver.session.EnqueueExportRequest(stale);
    Expect(driver.Frame(driver.Ready("acct-a", "char-a")).outcome == ExportRequestOutcome::SessionMismatch,
        "t06_old_token");
    Expect(driver.exports == 0, "t06_old_token_no_export");
}

void TestT07StaleUiSnapshotIsNotRetagged()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    const auto stale_ui = *driver.session.AcquireUiState();
    driver.Frame(driver.Ready("acct-a", "char-b"));
    driver.session.EnqueueFromUiSnapshot(stale_ui);
    const auto result = driver.Frame(driver.Ready("acct-a", "char-b"));
    Expect(result.outcome == ExportRequestOutcome::CharacterMismatch, "t07_not_retagged");
    Expect(result.request.session_generation == stale_ui.session_generation, "t07_keeps_old_session");
    Expect(driver.exports == 0, "t07_no_export");
}

void TestT08MapLoadLatchBeatsReadySnapshot()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    driver.session.EnqueueFromUiSnapshot(*driver.session.AcquireUiState());
    auto signals = driver.Ready("acct-a", "char-a");
    signals.map_load_latched = true;
    const auto result = driver.Frame(signals);
    Expect(result.outcome == ExportRequestOutcome::Loading, "t08_loading");
    Expect(driver.exports == 0, "t08_no_export");
    Expect(!driver.session.has_pending_request(), "t08_consumed");
}

void TestT09RequestThenMapLoad()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    driver.session.EnqueueFromUiSnapshot(*driver.session.AcquireUiState());
    auto signals = driver.Ready("acct-a", "char-a");
    signals.map_load_latched = true;
    signals.snapshot_world_ready = true;
    signals.snapshot_loading = false;
    Expect(driver.Frame(signals).outcome == ExportRequestOutcome::Loading, "t09_loading");
    Expect(driver.exports == 0, "t09_no_export");
}

void TestT10LoadingRequestDoesNotAutoRunLater()
{
    Driver driver;
    auto loading = driver.Ready("acct-a", "char-a");
    loading.snapshot_world_ready = false;
    loading.snapshot_loading = true;
    loading.sampled_persistent = false;
    loading.sampled_account.clear();
    loading.sampled_character.clear();
    driver.Frame(loading);
    driver.session.EnqueueFromUiSnapshot(*driver.session.AcquireUiState());
    Expect(driver.Frame(loading).outcome == ExportRequestOutcome::Loading, "t10_loading_reject");
    Expect(driver.exports == 0, "t10_no_export");
    driver.Frame(driver.Ready("acct-a", "char-a"));
    driver.Frame(driver.Ready("acct-a", "char-a"));
    Expect(driver.exports == 0, "t10_no_auto_export");
    Expect(!driver.session.has_pending_request(), "t10_not_pending");
}

void TestT11NewRequestAfterLoadingExportsOnce()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    driver.session.EnqueueFromUiSnapshot(*driver.session.AcquireUiState());
    auto loading = driver.Ready("acct-a", "char-a");
    loading.map_load_latched = true;
    Expect(driver.Frame(loading).outcome == ExportRequestOutcome::Loading, "t11_old_rejected");
    driver.Frame(driver.Ready("acct-a", "char-a"));
    const auto ui = driver.session.AcquireUiState();
    driver.session.EnqueueFromUiSnapshot(*ui);
    const auto result = driver.Frame(driver.Ready("acct-a", "char-a"));
    Expect(result.outcome == ExportRequestOutcome::Executed, "t11_new_executed");
    Expect(driver.exports == 1, "t11_once");
    Expect(result.request.session_generation == ui->session_generation, "t11_new_session_token");
}

void TestT12DisablePublishesConsistentUiImmediately()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    Expect(driver.session.AcquireUiState()->export_allowed, "t12_before");
    driver.session.SetDesiredEnabled(false);
    const auto ui = driver.session.AcquireUiState();
    Expect(!ui->collection_desired, "t12_desired");
    Expect(!ui->collecting, "t12_collecting");
    Expect(!ui->export_allowed, "t12_export");
    Expect(!TrackerShouldTreatSnapshotAsInteractive(*ui), "t12_tracker");
}

void TestT13StalePublishCannotReenable()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    auto stale = *driver.session.AcquireUiState();
    Expect(stale.export_allowed, "t13_stale_was_allowed");
    driver.session.SetDesiredEnabled(false);
    driver.session.PublishUi(stale);
    const auto ui = driver.session.AcquireUiState();
    Expect(!ui->collection_desired, "t13_desired");
    Expect(!ui->export_allowed, "t13_export");
    Expect(!ui->collecting, "t13_collecting");
    Expect(!TrackerShouldTreatSnapshotAsInteractive(*ui), "t13_tracker");
}

void TestT14DisableConsumesRequestAndReenableDoesNotRevive()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    driver.session.EnqueueFromUiSnapshot(*driver.session.AcquireUiState());
    driver.session.SetDesiredEnabled(false);
    Expect(driver.session.last_outcome() == ExportRequestOutcome::CollectionDisabled, "t14_rejected");
    Expect(!driver.session.has_pending_request(), "t14_consumed");
    auto stopped = driver.Ready("acct-a", "char-a");
    stopped.observation_active = false;
    driver.Frame(stopped);
    Expect(driver.exports == 0, "t14_no_export_while_off");
    driver.session.SetDesiredEnabled(true);
    driver.Settle("acct-a", "char-a");
    Expect(driver.exports == 0, "t14_reenable_no_export");
}

void TestT15ButtonsOnlyEnqueue()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    const auto ui = driver.session.AcquireUiState();
    driver.session.EnqueueFromUiSnapshot(*ui);
    driver.session.EnqueueFromUiSnapshot(*ui);
    Expect(driver.exports == 0, "t15_no_direct_export");
    Expect(driver.session.has_pending_request(), "t15_one_slot");
    const auto result = driver.Frame(driver.Ready("acct-a", "char-a"));
    Expect(result.outcome == ExportRequestOutcome::Executed, "t15_game_thread");
    Expect(driver.exports == 1, "t15_coalesced_once");
}

void TestT16CoalesceDoesNotMixContexts()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    const auto ui_a = *driver.session.AcquireUiState();
    driver.session.EnqueueFromUiSnapshot(ui_a);
    driver.session.EnqueueFromUiSnapshot(ui_a);
    ContractExportRequest other;
    other.account_key = "acct-a";
    other.character_key = "char-b";
    other.session_generation = ui_a.session_generation;
    driver.session.EnqueueExportRequest(other);
    Expect(driver.session.last_outcome() == ExportRequestOutcome::Superseded, "t16_superseded");
    const auto result = driver.Frame(driver.Ready("acct-a", "char-a"));
    Expect(result.outcome == ExportRequestOutcome::CharacterMismatch, "t16_latest_context");
    Expect(result.request.character_key == "char-b", "t16_not_mixed");
    Expect(driver.exports == 0, "t16_no_export");
    const auto ui = driver.session.AcquireUiState();
    Expect(ui->collection_desired == ui->export_allowed || !ui->export_allowed || ui->collection_desired,
        "t16_snapshot_present");
    Expect(!(ui->export_allowed && !ui->collection_desired), "t16_no_partial_enable");
}

void TestT17LoadingClickStaysRejectedWhenReady()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    auto loading = driver.Ready("acct-a", "char-a");
    loading.map_load_latched = true;
    driver.Frame(loading);
    const auto click = *driver.session.AcquireUiState();
    Expect(click.loading, "t17_click_loading");
    Expect(!click.export_allowed, "t17_click_blocked");
    Expect(click.account_key == "acct-a", "t17_key_kept");
    Expect(click.character_key == "char-a", "t17_character_kept");
    Expect(click.session_generation != 0, "t17_session_kept");
    driver.session.EnqueueFromUiSnapshot(click);
    const auto ready = driver.Frame(driver.Ready("acct-a", "char-a"));
    Expect(ready.outcome == ExportRequestOutcome::Loading, "t17_rejected");
    Expect(driver.exports == 0, "t17_no_export");
    Expect(!driver.session.has_pending_request(), "t17_consumed");
    driver.Frame(driver.Ready("acct-a", "char-a"));
    Expect(driver.exports == 0, "t17_not_revived");
    Expect(!driver.session.has_pending_request(), "t17_still_consumed");
    driver.session.EnqueueFromUiSnapshot(*driver.session.AcquireUiState());
    const auto again = driver.Frame(driver.Ready("acct-a", "char-a"));
    Expect(again.outcome == ExportRequestOutcome::Executed, "t17_new_click");
    Expect(driver.exports == 1, "t17_one_export");
}

void TestT18StalePublishAfterReenableIsDropped()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    const auto stale = *driver.session.AcquireUiState();
    Expect(stale.collecting && stale.export_allowed, "t18_stale_ready");
    driver.session.SetDesiredEnabled(false);
    driver.session.SetDesiredEnabled(true);
    driver.session.PublishUi(stale);
    const auto ui = driver.session.AcquireUiState();
    Expect(ui->collection_desired, "t18_desired");
    Expect(!ui->collecting, "t18_not_collecting");
    Expect(!ui->export_allowed, "t18_not_exportable");
    Expect(!TrackerShouldTreatSnapshotAsInteractive(*ui), "t18_not_interactive");
    driver.Frame(driver.Ready("acct-a", "char-a"));
    Expect(TrackerShouldTreatSnapshotAsInteractive(*driver.session.AcquireUiState()), "t18_fresh_frame");
}

void TestT19DisableBeforeSinkCancelsExport()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    driver.session.EnqueueFromUiSnapshot(*driver.session.AcquireUiState());
    const auto result = driver.Frame(driver.Ready("acct-a", "char-a"), [&] {
        driver.session.SetDesiredEnabled(false);
    });
    Expect(result.outcome == ExportRequestOutcome::CollectionDisabled, "t19_outcome");
    Expect(driver.exports == 0, "t19_no_export");
    Expect(!driver.session.has_pending_request(), "t19_consumed");
    const auto ui = driver.session.AcquireUiState();
    Expect(!ui->collection_desired, "t19_desired");
    Expect(!ui->collecting, "t19_collecting");
    Expect(!ui->export_allowed, "t19_export");
    Expect(!TrackerShouldTreatSnapshotAsInteractive(*ui), "t19_tracker");
    driver.session.SetDesiredEnabled(true);
    driver.Frame(driver.Ready("acct-a", "char-a"));
    Expect(driver.exports == 0, "t19_not_revived");
}

void TestT20CandidateIsNotReportedExecutedBeforeCommit()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    driver.session.EnqueueFromUiSnapshot(*driver.session.AcquireUiState());
    bool premature_execution = false;
    driver.Frame(driver.Ready("acct-a", "char-a"), [&] {
        premature_execution = driver.session.last_outcome() == ExportRequestOutcome::Executed;
        driver.session.SetDesiredEnabled(false);
    });
    Expect(!premature_execution, "t20_candidate_not_executed");
    Expect(driver.exports == 0, "t20_cancelled_before_commit");
}

void TestT21DisableAfterCommitKeepsOneDispatch()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    driver.session.EnqueueFromUiSnapshot(*driver.session.AcquireUiState());
    int dispatches = 0;
    bool sink_observed_disabled = false;
    bool sink_observed_new_generation = false;
    const auto result = driver.session.ProcessExportFrame(
        driver.Ready("acct-a", "char-a"),
        [&](const ContractExportRequest& request) {
            ++dispatches;
            sink_observed_disabled = !driver.session.AcquireUiState()->collection_desired;
            sink_observed_new_generation = request.session_generation != driver.session.session_generation();
        },
        {},
        [&] { driver.session.SetDesiredEnabled(false); });
    Expect(result.execute_export, "t21_dispatch_committed");
    Expect(result.outcome == ExportRequestOutcome::Executed, "t21_committed_outcome");
    Expect(dispatches == 1, "t21_single_dispatch_after_commit");
    Expect(sink_observed_disabled, "t21_sink_outside_mutex");
    Expect(sink_observed_new_generation, "t21_sink_can_revalidate_generation");
    Expect(!driver.session.AcquireUiState()->export_allowed, "t21_ui_stays_disabled");
    Expect(!driver.session.has_pending_request(), "t21_consumed");
    driver.session.SetDesiredEnabled(true);
    driver.Frame(driver.Ready("acct-a", "char-a"));
    Expect(dispatches == 1 && driver.exports == 0, "t21_no_replay");
}

void TestT22DisableAfterCommitAcrossThreads()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    driver.session.EnqueueFromUiSnapshot(*driver.session.AcquireUiState());
    std::latch committed(1);
    std::latch resume(1);
    int dispatches = 0;
    bool disabled_at_sink = false;
    ExportFrameResult result;
    const auto signals = driver.Ready("acct-a", "char-a");
    std::thread game_thread([&] {
        result = driver.session.ProcessExportFrame(
            signals,
            [&](const ContractExportRequest&) {
                ++dispatches;
                disabled_at_sink = !driver.session.AcquireUiState()->collection_desired;
            },
            {},
            [&] {
                committed.count_down();
                resume.wait();
            });
    });
    committed.wait();
    driver.session.SetDesiredEnabled(false);
    resume.count_down();
    game_thread.join();
    Expect(result.execute_export, "t22_committed_before_disable");
    Expect(dispatches == 1, "t22_one_dispatch");
    Expect(disabled_at_sink, "t22_disable_completed_before_sink");
    Expect(!TrackerShouldTreatSnapshotAsInteractive(*driver.session.AcquireUiState()), "t22_disabled_ui");
    Expect(!driver.session.has_pending_request(), "t22_no_pending");
}

void TestT23DisableBeforeCommitAcrossThreads()
{
    Driver driver;
    driver.Settle("acct-a", "char-a");
    driver.session.EnqueueFromUiSnapshot(*driver.session.AcquireUiState());
    std::latch candidate_ready(1);
    std::latch resume(1);
    int dispatches = 0;
    ExportFrameResult result;
    const auto signals = driver.Ready("acct-a", "char-a");
    std::thread game_thread([&] {
        result = driver.session.ProcessExportFrame(
            signals,
            [&](const ContractExportRequest&) { ++dispatches; },
            [&] {
                candidate_ready.count_down();
                resume.wait();
            });
    });
    candidate_ready.wait();
    driver.session.SetDesiredEnabled(false);
    driver.session.SetDesiredEnabled(true);
    resume.count_down();
    game_thread.join();
    Expect(!result.execute_export, "t23_no_commit_after_off_on");
    Expect(result.outcome == ExportRequestOutcome::CollectionDisabled, "t23_cancelled_outcome");
    Expect(dispatches == 0, "t23_zero_dispatches");
    Expect(!driver.session.AcquireUiState()->export_allowed, "t23_no_stale_ready_ui");
    Expect(!driver.session.has_pending_request(), "t23_consumed");
}

}

void RunExportRequestSessionTests()
{
    TestT01ReadySameSessionExportsOnce();
    TestT02LogoutBeforeDecision();
    TestT03AccountMismatch();
    TestT04CharacterMismatch();
    TestT05ReloginDoesNotReviveRequest();
    TestT06ReturnToSameCharacterKeepsOldRequestDead();
    TestT07StaleUiSnapshotIsNotRetagged();
    TestT08MapLoadLatchBeatsReadySnapshot();
    TestT09RequestThenMapLoad();
    TestT10LoadingRequestDoesNotAutoRunLater();
    TestT11NewRequestAfterLoadingExportsOnce();
    TestT12DisablePublishesConsistentUiImmediately();
    TestT13StalePublishCannotReenable();
    TestT14DisableConsumesRequestAndReenableDoesNotRevive();
    TestT15ButtonsOnlyEnqueue();
    TestT16CoalesceDoesNotMixContexts();
    TestT17LoadingClickStaysRejectedWhenReady();
    TestT18StalePublishAfterReenableIsDropped();
    TestT19DisableBeforeSinkCancelsExport();
    TestT20CandidateIsNotReportedExecutedBeforeCommit();
    TestT21DisableAfterCommitKeepsOneDispatch();
    TestT22DisableAfterCommitAcrossThreads();
    TestT23DisableBeforeCommitAcrossThreads();
}

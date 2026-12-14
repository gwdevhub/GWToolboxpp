add_executable(QuestProgressTests
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/main.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/store_tests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/service_tests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/journey_raw_observation_tests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/journey_baseline_transition_tests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/journey_baseline_candidate_lifecycle_tests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/journey_baseline_service_ingest_tests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/abandon_probe_tests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/chat_evidence_tests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/exporter_tests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/export_independence_tests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/export_request_session_tests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/export_character_folders_tests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/character_archive_tests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/character_inventory_archive_tests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/character_account_storage_archive_tests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/character_item_correlation_tests.cpp"
    "${CMAKE_SOURCE_DIR}/tests/QuestProgressTests/reward_completion_producer_tests.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestProgressExportLayout.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterArchiveCodec.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterArchiveStore.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterArchiveService.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterArchiveIngest.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterInventoryArchive.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterAccountStorageArchive.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterItemCorrelation.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterItemCorrelationArchive.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterItemCorrelationBridge.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestChatEvidence.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestProgressReducer.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestProgressJsonCodec.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestProgressStore.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestSessionIdentity.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestProgressService.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestAbandonProbe.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestMissionSnapshot.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestCharacterJourney.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestJourneyBaselineTransition.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestJourneyBaselineCandidates.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestProgressContractExporter.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Utils/AtomicJsonFile.cpp"
)

target_include_directories(QuestProgressTests PRIVATE
    "${CMAKE_SOURCE_DIR}/GWToolboxdll"
)

target_link_libraries(QuestProgressTests PRIVATE glaze::glaze)

# Offline console target: no GWCA, ImGui, or injected DLL runtime.
set_target_properties(QuestProgressTests PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    FOLDER "Tests"
)

set_source_files_properties(
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestProgressReducer.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestProgressJsonCodec.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestProgressStore.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestSessionIdentity.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestProgressService.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestAbandonProbe.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestChatEvidence.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestMissionSnapshot.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestCharacterJourney.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestJourneyBaselineTransition.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestJourneyBaselineCandidates.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestProgressContractExporter.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/QuestProgressExportLayout.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterArchiveCodec.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterArchiveStore.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterArchiveService.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterArchiveIngest.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterInventoryArchive.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterAccountStorageArchive.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterItemCorrelation.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterItemCorrelationArchive.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Modules/CharacterItemCorrelationBridge.cpp"
    "${CMAKE_SOURCE_DIR}/GWToolboxdll/Utils/AtomicJsonFile.cpp"
    PROPERTIES SKIP_PRECOMPILE_HEADERS ON
)

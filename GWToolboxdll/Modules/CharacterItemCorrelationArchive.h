#pragma once

#include <Modules/CharacterInventoryArchive.h>
#include <Modules/CharacterItemCorrelationOwned.h>

#include <string>
#include <string_view>

namespace QuestProgress::Archive {

[[nodiscard]] std::string BuildItemCorrelationPayloadJson(const OwnedItemCorrelationEvent& ev);

[[nodiscard]] InventoryArchiveIngestResult IngestItemCorrelationEvent(
    CharacterArchiveService& archive,
    std::string_view account_uuid,
    std::string_view character_uuid,
    const OwnedItemCorrelationEvent& ev,
    std::string_view confidence);

} // namespace QuestProgress::Archive

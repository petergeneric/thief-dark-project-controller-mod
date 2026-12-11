#include "wheel_layout.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

namespace gamepad {
namespace {

struct Reservation {
    std::size_t first;
    std::size_t winner;
};

struct Reservations {
    std::array<std::optional<Reservation>, weapon_slots> slots;
    std::vector<std::size_t> rest;
};

Reservations reserve_weapons(std::span<const InventoryEntry> weapons) {
    Reservations result{};
    for (std::size_t i = 0; i < weapons.size(); ++i) {
        const auto classification = weapons[i].weapon;
        if (!classification.slot) {
            result.rest.push_back(i);
            continue;
        }
        auto& owner = result.slots[static_cast<std::size_t>(*classification.slot)];
        if (!owner) {
            owner = Reservation{i, i};
        } else if (classification.preferred) {
            result.rest.push_back(std::exchange(owner->winner, i));
        } else {
            result.rest.push_back(i);
        }
    }
    return result;
}

void regroup_weapons(std::vector<InventoryEntry>& entries) {
    const auto non_weapons = std::ranges::stable_partition(
        entries, [](const InventoryEntry& entry) { return entry.kind == InventoryKind::Weapon; });
    const std::span weapons{entries.begin(), non_weapons.begin()};
    auto [reserved, rest] = reserve_weapons(weapons);
    std::vector<Reservation> members;
    for (const auto& owner : reserved) {
        if (owner) {
            members.push_back(*owner);
        }
    }
    std::ranges::sort(members, {}, &Reservation::first);

    // Put reserved categories on the first page, in the order encountered.
    std::vector<InventoryEntry> packed;
    packed.reserve(weapons.size());
    for (const auto& owner : members) {
        packed.push_back(std::move(weapons[owner.winner]));
    }
    for (const auto i : rest) {
        packed.push_back(std::move(weapons[i]));
    }
    std::ranges::move(packed, weapons.begin());
}

std::pair<std::vector<WheelEntry>, bool> place_weapons(std::span<const InventoryEntry> weapons) {
    std::vector<WheelEntry> slots;
    bool placeholders = false;
    for (std::size_t start = 0; start < weapons.size(); start += weapon_slots) {
        const auto page = weapons.subspan(start, std::min(weapon_slots, weapons.size() - start));
        if (std::ranges::none_of(page,
                                 [](const InventoryEntry& entry) { return entry.weapon.slot.has_value(); })) {
            slots.insert(slots.end(), page.begin(), page.end());
            continue;
        }

        // Reservations apply per page so overflow duplicates remain selectable.
        placeholders |= start == 0;
        auto [positions, unreserved] = reserve_weapons(page);
        std::ranges::sort(unreserved);
        auto spare = unreserved.begin();
        for (const auto& position : positions) {
            if (position) {
                slots.emplace_back(page[position->winner]);
            } else if (spare != unreserved.end()) {
                slots.emplace_back(page[*spare++]);
            } else {
                slots.emplace_back(std::nullopt);
            }
        }
    }
    return {std::move(slots), placeholders};
}

bool same_layout_entry(const InventoryEntry& previous, const InventoryEntry& current) {
    return previous.object_id == current.object_id && previous.name == current.name &&
           previous.kind == current.kind && previous.weapon == current.weapon &&
           previous.compass == current.compass;
}

}

std::expected<void, const char*> InventoryLayout::refresh(std::span<const std::int32_t> ids,
                                                          InventoryReadMode mode, const ReadEntries& read) {
    auto update = refresh_inventory(entries_, ids, mode, read);
    if (!update) {
        return std::unexpected(update.error());
    }
    if (auto& entries = *update) {
        if (!std::ranges::equal(entries_, *entries, same_layout_entry)) {
            regroup_weapons(*entries);
        }
        entries_ = std::move(*entries);
    }
    return {};
}

std::expected<void, const char*> InventoryLayout::refresh_with_pending_poll(std::span<const std::int32_t> ids,
                                                                            const ReadEntries& read) {
    // Preserve the layout order by applying membership changes before rereading retained metadata.
    static_cast<void>(refresh(ids, InventoryReadMode::NewEntriesOnly, read));
    return refresh(ids, InventoryReadMode::AllEntries, read);
}

WheelContents InventoryLayout::snapshot() const {
    const auto first_non_weapon = std::ranges::find_if(
        entries_, [](const InventoryEntry& entry) { return entry.kind != InventoryKind::Weapon; });
    auto [weapons, placeholders] = place_weapons(std::span{entries_.begin(), first_non_weapon});

    WheelContents contents;
    contents.wheels_[Wheel::Weapons] = std::move(weapons);
    contents.weapon_placeholders_ = placeholders;
    const std::span non_weapons{first_non_weapon, entries_.end()};
    auto& items = contents.wheels_[Wheel::Items];
    std::ranges::copy_if(non_weapons, std::back_inserter(items), [](const auto& entry) {
        return entry.kind == InventoryKind::Item && entry.compass;
    });
    std::ranges::copy_if(non_weapons, std::back_inserter(items), [](const auto& entry) {
        return entry.kind == InventoryKind::Item && !entry.compass;
    });
    std::ranges::copy_if(non_weapons, std::back_inserter(items),
                         [](const auto& entry) { return entry.kind == InventoryKind::Loot; });
    return contents;
}

}

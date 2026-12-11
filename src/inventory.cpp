#include "inventory.hpp"

#include "ascii.hpp"
#include "pixel_art.hpp"

#include <algorithm>
#include <format>
#include <memory>
#include <utility>

namespace gamepad {
namespace {

using dark::ComRef;
using dark::ObjectId;
using namespace std::chrono_literals;

ObjectId parent(const ComRef<dark::ITraitManager>& traits, ObjectId object) noexcept {
    const auto archetype = dark::archetype(traits, object);
    return archetype == object ? 0 : archetype;
}

struct KnownWeapon {
    std::string_view name;
    ObjectId id;
    WeaponClass classification;
};

constexpr auto known_weapons = std::to_array<KnownWeapon>({
    {"Blackjack", -2430, {WeaponSlot::Blackjack}},
    {"Broadhead", -127, {WeaponSlot::Broadhead}},
    {"EarthArrow", -2443, {WeaponSlot::EarthArrow}},
    {"Firearr", -234, {WeaponSlot::FireArrow}},
    {"GasArrow", -2531, {WeaponSlot::GasArrow}},
    {"Noise", -129, {WeaponSlot::Noisemaker}},
    {"RopeArrow", -2603, {WeaponSlot::RopeArrow, true}},
    {"RopeyArrow", -3113, {WeaponSlot::RopeArrow}},
    {"Swords", -1265, {WeaponSlot::Sword}},
    {"Water", -128, {WeaponSlot::WaterArrow}},
});
static_assert(std::ranges::is_sorted(known_weapons, ascii_case_insensitive_less, &KnownWeapon::name));

std::string_view trim_ascii(std::string_view text) noexcept {
    constexpr std::string_view whitespace = " \t\n\r\f";
    const auto start = text.find_first_not_of(whitespace);
    return start == text.npos ? std::string_view{}
                              : text.substr(start, text.find_last_not_of(whitespace) - start + 1);
}

WeaponClass weapon_class(std::string_view model, std::span<const ObjectId> named_objects,
                         std::span<const std::string> names) noexcept {
    if (ascii_case_insensitive_equals(trim_ascii(model), "swordcon")) {
        return {WeaponSlot::Sword, true};
    }
    for (std::size_t i = 0; i < names.size(); ++i) {
        const auto& name = names[i];
        const auto match =
            std::ranges::lower_bound(known_weapons, name, ascii_case_insensitive_less, &KnownWeapon::name);
        if (match != known_weapons.end() && ascii_case_insensitive_equals(name, match->name)) {
            // A fan mission can have a different archetype with the same name.
            return match->id == named_objects[i] ? match->classification : WeaponClass{};
        }
    }
    return {};
}

bool compass_name(std::string_view name) noexcept {
    constexpr std::string_view needle = "compass2";
    return std::ranges::search(name, needle, {}, ascii_lower).begin() != name.end();
}

}

bool InventoryService::poll_due(std::chrono::steady_clock::time_point now) const noexcept {
    return !last_poll_ || now - *last_poll_ >= 200ms;
}

void InventoryService::poll_changes() {
    if (poll_due(std::chrono::steady_clock::now())) {
        static_cast<void>(refresh(InventoryReadMode::NewEntriesOnly));
    }
}

std::expected<WheelContents, const char*> InventoryService::opening_snapshot() {
    if (const auto refreshed = refresh(InventoryReadMode::AllEntries); !refreshed) {
        return std::unexpected(refreshed.error());
    }
    return layout_.snapshot();
}

std::expected<void, const char*> InventoryService::refresh(InventoryReadMode mode) {
    const auto now = std::chrono::steady_clock::now();
    const bool pending_poll = mode == InventoryReadMode::AllEntries && poll_due(now);
    last_poll_ = now;
    const auto object = dark::script_service<dark::IObjectService>(manager_);
    if (!object) {
        return std::unexpected("[gamepad] Inventory unavailable: object service missing.");
    }
    const auto player = dark::named_object(object, "Player");
    const auto current = player > 0 ? std::optional{player} : std::nullopt;
    if (player_ != current) {
        layout_.clear();
        player_ = current;
    }
    if (!player_) {
        return std::unexpected("[gamepad] Inventory unavailable: Player object not found.");
    }
    auto contain = manager_.query<dark::IContainSys>();
    if (!contain) {
        return std::unexpected("[gamepad] Inventory unavailable: containment service missing.");
    }
    auto* iterator = dark::begin_contents(contain, player);
    if (!iterator) {
        return std::unexpected("[gamepad] Inventory unavailable: could not start containment query.");
    }

    std::vector<ObjectId> ids;
    {
        const auto end = [&](dark::ContainIter* query) { dark::end_contents(contain, query); };
        const std::unique_ptr<dark::ContainIter, decltype(end)> traversal{iterator, end};
        for (bool more = !iterator->done; more; more = dark::next_content(contain, iterator)) {
            if (iterator->object > 0) {
                ids.push_back(iterator->object);
            }
        }
    }

    const auto read = [&](std::span<const ObjectId> requested) {
        return read_entries(contain, object, requested);
    };
    if (pending_poll) {
        return layout_.refresh_with_pending_poll(ids, read);
    }
    return layout_.refresh(ids, mode, read);
}

std::expected<std::vector<InventoryEntry>, const char*>
InventoryService::read_entries(const ComRef<dark::IContainSys>& contain,
                               const ComRef<dark::IObjectService>& object, std::span<const ObjectId> ids) {
    const auto count = dark::stack_count_property(contain);
    const dark::DataService data{manager_, allocator_};
    const auto traits = manager_.query<dark::ITraitManager>();
    const auto objects = manager_.query<dark::IObjectSystem>();
    const auto properties = manager_.query<dark::IPropertyManager>();
    if (!properties) {
        return std::unexpected("[gamepad] Inventory unavailable: property manager missing.");
    }
    const auto type = dark::named_property<dark::IIntProperty>(properties, "InvType");
    if (!type) {
        return std::unexpected("[gamepad] Inventory unavailable: InvType property missing.");
    }
    const auto model_names = dark::named_property<dark::ILabelProperty>(properties, "ModelName");
    const auto loot = dark::named_property<dark::ILootProperty>(properties, "Loot");
    const auto is_loot = dark::named_object(object, "IsLoot");

    std::vector<InventoryEntry> entries;
    entries.reserve(ids.size());
    for (const auto id : ids) {
        std::array<ObjectId, 64> named_objects;
        std::vector<std::string> names;
        bool has_fallback_name = false;
        std::size_t depth = 0;
        for (auto ancestor = id; ancestor && depth < named_objects.size();
             ancestor = parent(traits, ancestor)) {
            if (const auto* name = dark::object_name(objects, ancestor)) {
                named_objects[names.size()] = ancestor;
                names.emplace_back(name);
                has_fallback_name |= depth < 2;
            }
            ++depth;
        }
        const auto* model = dark::label(model_names, id);
        const std::string_view model_name = model ? model : "";
        InventoryEntry entry;
        entry.object_id = id;
        const auto values = dark::loot_values(loot, id);
        if ((values && std::ranges::any_of(*values, [](auto value) { return value > 0; })) ||
            (is_loot && dark::has_donor(traits, id, is_loot))) {
            entry.kind = InventoryKind::Loot;
        } else {
            switch (dark::integer(type, id).value_or(0)) {
            case 2:
                entry.kind = InventoryKind::Weapon;
                entry.weapon = weapon_class(model_name, std::span{named_objects}.first(names.size()), names);
                break;
            case 1:
                entry.kind = InventoryKind::Item;
                entry.compass = std::ranges::any_of(names, compass_name);
                break;
            default:
                break;
            }
        }
        entry.pixel_art = find_icon(model_name, names);
        // Dark resolves the quoted, localised breakdown in a generated @LOOT name here.
        entry.name = data.object_string(id, "objnames");
        if (entry.name.empty()) {
            entry.name = has_fallback_name ? std::move(names.front()) : std::format("obj {}", id);
        }
        if (const auto amount = dark::integer(count, id); amount && *amount > 0) {
            entry.stack_count = std::min(*amount, 65535);
        }
        entries.push_back(std::move(entry));
    }
    return entries;
}

}

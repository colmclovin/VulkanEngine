#include "MachineIO.h"
#include "../Components/Components.h"
#include "../Components/MachineInventoryComponent.h"
#include "../Game/FuelDatabase.h"

namespace MachineIO {
namespace {

// Furnaces, miners and generators all carry fuelBuffer/loadedFuelType
template <typename T>
bool FuelFits(const T &m, ItemId item) {
    return m.fuelBuffer < MAX_FUEL_FROM_BELTS && (m.fuelBuffer == 0 || m.loadedFuelType == item);
}
template <typename T>
void AddFuel(T &m, ItemId item) {
    m.fuelBuffer++;
    m.loadedFuelType = item;
}

bool SlotsFit(const std::vector<MachineSlot> &slots, ItemId item) {
    for (auto &s : slots)
        if (s.item == item && s.count < s.capacity) return true;
    for (auto &s : slots)
        if (s.item == ItemId::None) return true;
    return false;
}

} // namespace

bool CanAccept(entt::registry &reg, entt::entity e, ItemId item) {
    if (!reg.valid(e) || item == ItemId::None) return false;
    if (FuelDatabase::IsFuel(item)) {
        if (auto *f = reg.try_get<FurnaceComponent>(e)) return FuelFits(*f, item);
        if (auto *m = reg.try_get<MinerComponent>(e)) return FuelFits(*m, item);
        if (auto *g = reg.try_get<PowerGeneratorComponent>(e)) return FuelFits(*g, item);
    }
    if (auto *inv = reg.try_get<MachineInventoryComponent>(e)) return SlotsFit(inv->inputs, item);
    return false;
}

bool TryAccept(entt::registry &reg, entt::entity e, ItemId item) {
    if (!CanAccept(reg, e, item)) return false;
    if (FuelDatabase::IsFuel(item)) {
        if (auto *f = reg.try_get<FurnaceComponent>(e)) { AddFuel(*f, item); return true; }
        if (auto *m = reg.try_get<MinerComponent>(e)) { AddFuel(*m, item); return true; }
        if (auto *g = reg.try_get<PowerGeneratorComponent>(e)) { AddFuel(*g, item); return true; }
    }
    auto &inv = reg.get<MachineInventoryComponent>(e);
    return MachineInventoryComponent::AddToSlots(inv.inputs, item, 1) == 0;
}

ItemId PeekOutput(entt::registry &reg, entt::entity e) {
    if (!reg.valid(e)) return ItemId::None;
    if (auto *m = reg.try_get<MinerComponent>(e))
        return (m->outputItem != ItemId::None && m->outputBuffer > 0) ? m->outputItem : ItemId::None;
    if (auto *inv = reg.try_get<MachineInventoryComponent>(e))
        for (auto &s : inv->outputs)
            if (s.item != ItemId::None && s.count > 0) return s.item;
    return ItemId::None;
}

ItemId TakeOutput(entt::registry &reg, entt::entity e) {
    ItemId item = PeekOutput(reg, e);
    if (item == ItemId::None) return item;
    if (auto *m = reg.try_get<MinerComponent>(e)) {
        m->outputBuffer--;
        return item;
    }
    auto &inv = reg.get<MachineInventoryComponent>(e);
    MachineInventoryComponent::RemoveFromSlots(inv.outputs, item, 1);
    return item;
}

} // namespace MachineIO

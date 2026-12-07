// DebugUI.cpp
#include "DebugUI.h"
#include "../Systems/BeltNetwork.h"
#include "../Systems/PowerNetwork.h"
#include "../Game/WorldState.h"
#include "../Game/OreDepositMap.h"
#include "../Rendering/WorldOverlay.h"
#include "../Utils/GpuNoiseMatch.h"
#include <imgui.h>
#include "../Components/Components.h"
#include "../Game/Camera3D.h"
#include "../Utils/GameSettings.h"
#include "../Audio/AudioEngine.h"
#include "../Game/CraftingSystem.h"
#include "../Game/RecipeDatabase.h"
#include <entt/entt.hpp>
#include "../Game/TechState.h"
void DebugUI::Draw(entt::registry &registry, RenderSystem *renderSystem, Camera3D *camera, GameSettings &settings, AudioEngine *audioEngine, entt::entity m_PlayerEntity, entt::entity m_InspectedEntity, ItemId &selectedItem, TechState &techState) {

    if (m_ShowDemo) {
        ImGui::ShowDemoWindow(&m_ShowDemo);
    }

    ImGui::Begin("Inspector");

    if (ImGui::BeginTabBar("InspectorTabs")) {

        if (ImGui::BeginTabItem("Overview")) {
            DrawStats(registry);
            ImGui::Separator();
            DrawEntityList(registry);

            ImGui::EndTabItem();
        }


        if (ImGui::BeginTabItem("Settings")) {
            DrawSettingsTab(camera, settings, audioEngine);
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }
    ImGui::End();
   
    DrawInventory(registry, m_PlayerEntity, selectedItem);

    DrawCrafting(registry, m_PlayerEntity);

    DrawMachineInspector(registry, m_InspectedEntity);
    
    DrawTechTree(registry, m_PlayerEntity, techState);
}

void DebugUI::DrawStats(entt::registry &registry) {
    ImGui::Text("Frame time: %.3f ms", 1000.0f / ImGui::GetIO().Framerate);
    ImGui::Text("Frame rate: %.3f fps", ImGui::GetIO().Framerate);
    size_t liveCount = 0;
    for (auto entity : registry.storage<entt::entity>()) {
        if (registry.valid(entity)) liveCount++;
    }
    ImGui::Text("Total entities: %zu", liveCount);
    ImGui::Checkbox("Show Demo Window", &m_ShowDemo);
}
void DebugUI::DrawInventory(entt::registry& registry, entt::entity player, ItemId& selectedItem) {
    if (!registry.valid(player) || !registry.any_of<InventoryComponent>(player)) return;
    auto& inv = registry.get<InventoryComponent>(player);

    ImGui::Begin("Inventory");
    for (int i = 0; i < (int)inv.slots.size(); i++) {
        auto& slot = inv.slots[i];
        if (slot.item == ItemId::None) continue;

        ImGui::PushID(i);
        bool isSelected = (slot.item == selectedItem);

        char label[128];
        snprintf(label, sizeof(label), "%s x%d", ItemDatabase::Get(slot.item).name.c_str(), slot.count);

        if (ImGui::Selectable(label, isSelected)) {
            selectedItem = isSelected ? ItemId::None : slot.item; // click again to deselect
        }
        ImGui::PopID();
    }
    ImGui::End();
}
void DebugUI::DrawCrafting(entt::registry& registry, entt::entity player) {
    ImGui::Begin("Crafting");
    for (const auto& recipe : RecipeDatabase::GetAll()) {
        bool canCraft = CraftingSystem::CanCraft(registry, player, recipe);
        ImGui::BeginDisabled(!canCraft);
        if (ImGui::Button(recipe.name.c_str())) {
            CraftingSystem::TryCraft(registry, player, recipe);
        }
        ImGui::EndDisabled();
    }
    ImGui::End();
}

void DebugUI::DrawEntityList(entt::registry& registry) {
    auto view = registry.view<SpriteComponent>();
    for (auto entity : view) {
        auto& sprite = view.get<SpriteComponent>(entity);
        ImGui::PushID(static_cast<int>(entity));
        if (ImGui::TreeNode("Entity")) {
            ImGui::DragFloat2("Position", &sprite.transform.Position.x);
            ImGui::DragFloat2("Size", &sprite.transform.Scale.x);
            ImGui::ColorEdit4("Color", &sprite.color.x);
            ImGui::TreePop();
        }
        ImGui::PopID();
    }
}

void DebugUI::DrawGraphicsSettings(GameSettings& settings) {
    GraphicsSettings &g = settings.graphics;
    bool changed = false;

    const char *presets[] = { "Low", "Medium", "High", "Ultra", "Custom" };
    int preset = g.preset;
    if (ImGui::Combo("Quality Preset", &preset, presets, IM_ARRAYSIZE(presets))) g.ApplyPreset(preset);

    int scalePercent = static_cast<int>(g.renderScale * 100.0f + 0.5f);
    if (ImGui::SliderInt("Render Scale", &scalePercent, 50, 100, "%d%%")) {
        g.renderScale = (scalePercent / 5) * 5 / 100.0f;   // 5% steps, matching VulkanEngine::SetRenderScale
        changed = true;
    }
    ImGui::SetItemTooltip("3D resolution as a percent of the window. Lower = much faster on weak GPUs; the UI stays sharp.");

    changed |= ImGui::SliderFloat("Tree Detail Distance", &g.treeDetailDistance, 10.0f, 300.0f, "%.0f");
    ImGui::SetItemTooltip("Trees closer than this use the full model; farther ones use simpler versions.");

    bool unlimited = g.treeDrawDistance <= 0.0f;
    if (ImGui::Checkbox("Unlimited Tree Distance", &unlimited)) {
        g.treeDrawDistance = unlimited ? 0.0f : 600.0f;
        changed = true;
    }
    if (!unlimited) {
        changed |= ImGui::SliderFloat("Tree Draw Distance", &g.treeDrawDistance, 100.0f, 1500.0f, "%.0f");
        ImGui::SetItemTooltip("Trees farther than this from the center of the view are hidden.");
    }

    const char *shadowModes[] = { "Off", "Low", "Medium", "High" };
    changed |= ImGui::Combo("Tree Shadows", &g.treeShadows, shadowModes, IM_ARRAYSIZE(shadowModes));
    ImGui::SetItemTooltip("Low/Medium draw shadows from simpler trees. Off is the biggest saving.");

    changed |= ImGui::SliderFloat("Shadow Distance", &g.shadowDistance, 50.0f, 500.0f, "%.0f");
    ImGui::SetItemTooltip("Size of the area around the player that gets shadows. Smaller = faster and sharper.");

    if (changed) g.preset = GraphicsSettings::Custom;
}

void DebugUI::DrawSettingsTab(Camera3D* camera, GameSettings& settings, AudioEngine* audioEngine) {
    if (ImGui::CollapsingHeader("Graphics", ImGuiTreeNodeFlags_DefaultOpen)) {
        DrawGraphicsSettings(settings);
    }

    if (ImGui::CollapsingHeader("Camera - Free Fly", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::SliderFloat("Move Speed##freefly", &settings.freeFlyMoveSpeed, 0.5f, 20.0f)) {
            camera->SetMovementSpeed(settings.freeFlyMoveSpeed);
        }
        if (ImGui::SliderFloat("Mouse Sensitivity", &settings.freeFlySensitivity, 0.01f, 1.0f)) {
            camera->SetMouseSensitivity(settings.freeFlySensitivity);
        }
    }

    if (ImGui::CollapsingHeader("Camera - Isometric", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::SliderFloat("Rotate Speed", &settings.isoRotateSpeed, 1.0f, 30.0f)) {
            camera->SetIsoRotateSpeed(settings.isoRotateSpeed);
        }
        if (ImGui::SliderFloat("Distance", &settings.isoDistance, 5.0f, 60.0f)) {
            camera->SetIsoDistance(settings.isoDistance);
        }
        if (ImGui::SliderFloat("Pitch", &settings.isoPitch, 10.0f, 80.0f)) {
            camera->SetIsoPitch(settings.isoPitch);
        }
        ImGui::SliderFloat("Zoom Speed", &settings.isoZoomSpeed, 0.1f, 10.0f);


    }
    if (ImGui::CollapsingHeader("Audio", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::SliderFloat("Master Volume", &settings.masterVolume, 0.0f, 1.0f)) {
            audioEngine->SetMasterVolume(settings.masterVolume);
        }
        if (ImGui::SliderFloat("Music Volume", &settings.musicVolume, 0.0f, 1.0f)) {
            audioEngine->SetMusicVolume(settings.musicVolume);
        }
        if (ImGui::SliderFloat("SFX Volume", &settings.sfxVolume, 0.0f, 1.0f)) {
            audioEngine->SetSFXVolume(settings.sfxVolume);
        }
    }

    if (ImGui::CollapsingHeader("Player", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::SliderFloat("Move Speed##player", &settings.playerMoveSpeed, 0.5f, 200.0f);
        ImGui::SliderFloat("Run Speed##player", &settings.playerRunSpeed, 0.5f, 200.0f);
        if (ImGui::SliderFloat("Pan Speed", &settings.isoPanSpeed, 0.5f, 200.0f))
        {
            camera->SetIsoPanSpeed(settings.isoPanSpeed);
        }
        if(ImGui::SliderFloat("Pan Run Speed", &settings.isoPanRunSpeed, 0.5f, 200.0f)){
			camera->SetIsoPanRunSpeed(settings.isoPanRunSpeed);

        }
        // consumed directly by Game::MovePlayer each frame — see note below
    }

    if (ImGui::CollapsingHeader("Terrain Generation", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::DragInt("Grid Width", &settings.terrain.gridWidth, 1, 8, 512);
        ImGui::DragInt("Grid Depth", &settings.terrain.gridDepth, 1, 8, 512);
        ImGui::DragFloat("Cell Size", &settings.terrain.cellSize, 0.1f, 0.1f, 10.0f);
        ImGui::DragFloat("Height Scale", &settings.terrain.heightScale, 0.1f, 0.0f, 50.0f);
        ImGui::DragFloat("Noise Scale", &settings.terrain.noiseScale, 0.001f, 0.001f, 1.0f, "%.3f");
        ImGui::DragInt("Seed", &settings.terrain.seed, 1, 0, 99999);

        if (ImGui::Button("Regenerate Terrain")) {
            m_RegenerateTerrainRequested = true;
        }
    }
    if (ImGui::Button("Save Settings")) {
        settings.SaveToFile("settings.json");
    }
    ImGui::SameLine();
    if (ImGui::Button("Reload Settings")) {
        settings = GameSettings::LoadFromFile("settings.json");
    }

    ImGui::Checkbox("Infinite Items (testing)", &settings.infiniteItems);

    if (ImGui::CollapsingHeader("Rendering")) {
        ImGui::Checkbox("Show Bounds Boxes", &settings.showBoundsDebug);
        ImGui::Checkbox("Show Placement Grid", &settings.showGridDebug);
        ImGui::Checkbox("Wireframe Mode", &settings.wireframeMode);
        ImGui::ColorEdit4("Clear Color", &settings.clearColor.x);
    }
}
void DebugUI::DrawPowerStatus(entt::entity target) {
    if (!m_Power) return;
    const int net = m_Power->GetNetworkOf(target);
    if (net < 0) {
        ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.3f, 1.0f), "Power: not connected (no pole in range)");
        return;
    }
    const auto info = m_Power->GetNetworkInfo(net);
    if (info.powered)
        ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.4f, 1.0f), "Power: network #%d, powered", net);
    else
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "Power: network #%d, %s", net,
                           info.generators == 0 ? "no generator" : (info.demand ? "generators out of fuel" : "idle (nothing needs power)"));
    ImGui::Text("  %d poles, %d machines, %d/%d generators running", info.poles, info.consumers, info.burningGenerators, info.generators);
}

void DebugUI::DrawTileInfo(entt::registry &registry, WorldState &world, const GameSettings &settings, const CursorState &cursor) {
    if (!cursor.tileInfoOpen || !*cursor.tileInfoOpen) return;
    const GridCoord c = cursor.inspectedCell;
    const float cs = settings.terrain.cellSize;
    const float x = c.x * cs, z = c.z * cs, seed = (float)settings.terrain.seed;

    ImGui::SetNextWindowSize(ImVec2(300, 0), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Tile", cursor.tileInfoOpen)) {
        ImGui::End();
        return;
    }
    ImGui::Text("Cell (%d, %d)", c.x, c.z);
    const float h = GpuNoiseMatch::SampleSurfaceHeight(x, z, seed);
    ImGui::Text("Height: %.2f", h);
    static const char *biomes[] = { "Plains", "Desert", "Tundra", "Hills", "Mountains", "Lake" };
    const int biome = GpuNoiseMatch::DetermineBiome(x, z, seed);
    ImGui::Text("Biome: %s", (biome >= 0 && biome < 6) ? biomes[biome] : "?");
    if (GpuNoiseMatch::IsWading(x, z, h, seed)) ImGui::Text("Water: shallow (slows you down)");

    ImGui::Separator();
    if (auto deposit = OreDepositMap::GetDepositAt(x, z, settings.terrain.seed)) {
        const float left = world.depletionMap.GetRemainingFraction(c.x, c.z);
        ImGui::Text("Ore: %s", ItemDatabase::Get(deposit->item).name.c_str());
        ImGui::Text("Remaining: %.0f%% of %.0f", left * 100.0f, deposit->amount);
    } else {
        ImGui::Text("Ore: none");
    }

    ImGui::Separator();
    const entt::entity occupant = world.placementGrid.GetEntityAt(c);
    if (registry.valid(occupant)) {
        const char *name = "something";
        if (registry.any_of<MinerComponent>(occupant)) name = "Miner";
        else if (registry.any_of<FurnaceComponent>(occupant)) name = "Furnace";
        else if (registry.any_of<AssemblerComponent>(occupant)) name = "Assembler";
        else if (registry.any_of<BeltComponent>(occupant)) name = "Belt";
        else if (registry.any_of<InserterComponent>(occupant)) name = "Inserter";
        else if (registry.any_of<PowerGeneratorComponent>(occupant)) name = "Generator";
        else if (registry.any_of<PowerPoleComponent>(occupant)) name = "Power pole";
        ImGui::Text("Occupied by: %s", name);
    } else {
        ImGui::Text("Free to build");
    }
    if (m_Power) {
        const entt::entity pole = m_Power->PoleCovering(glm::vec3(x, h, z));
        if (registry.valid(pole)) {
            const int net = m_Power->GetNetworkOf(pole);
            ImGui::Text("Power: covered by network #%d (%s)", net, m_Power->GetNetworkInfo(net).powered ? "powered" : "unpowered");
        } else {
            ImGui::Text("Power: no coverage");
        }
    }
    ImGui::End();
}

void DebugUI::DrawMachineInspector(entt::registry &registry, entt::entity target) {
    if (!registry.valid(target)) return;

    ImGui::Begin("Machine Inspector");
    if (registry.any_of<PowerConsumerComponent, PowerGeneratorComponent>(target)) {
        DrawPowerStatus(target);
        ImGui::Separator();
    }
    if (registry.any_of<PowerPoleComponent>(target)) {
        ImGui::Text("Type: Power Pole");
        ImGui::Text("Wire reach: %.0f, supply area: %.0f x %.0f", PowerNetwork::WIRE_REACH, PowerNetwork::SUPPLY_HALF * 2.0f,
                    PowerNetwork::SUPPLY_HALF * 2.0f);
        DrawPowerStatus(target);
    }

    if (registry.any_of<MinerComponent>(target)) {
        auto &miner = registry.get<MinerComponent>(target);
        ImGui::Text("Type: Miner");
        ImGui::Text("Status: %s", (miner.fuelRemaining > 0.0f) ? "Running" : "Idle (no fuel)");
        ImGui::Text("Output item: %s", miner.outputItem != ItemId::None ? ItemDatabase::Get(miner.outputItem).name.c_str() : "None");
        ImGui::Text("Output buffer: %d / %d", miner.outputBuffer, miner.outputBufferCapacity);
        ImGui::Text("Powered: %s", miner.runningOnPower ? "Yes" : "No");
        if (miner.runningOnPower) {
            ImGui::Text("Power usage: %.1f/s", miner.powerUsage);
        } else {
            ImGui::Text("Fuel: %s x%d, %.1fs remaining",
                        miner.loadedFuelType != ItemId::None ? ItemDatabase::Get(miner.loadedFuelType).name.c_str() : "none",
                        miner.fuelBuffer, miner.fuelRemaining);
        }
    }

    if (registry.any_of<FurnaceComponent>(target)) {
        auto &furnace = registry.get<FurnaceComponent>(target);
        ImGui::Text("Type: Furnace");
        ImGui::Text("Status: %s", furnace.isCooking ? "Cooking" : "Idle");
        if (furnace.isCooking) ImGui::Text("Cook timer: %.1fs left", furnace.cookTimer);
        ImGui::Text("Powered: %s", furnace.runningOnPower ? "Yes" : "No");
        ImGui::Text("Power source: %s", furnace.runningOnPower ? "Electricity" : "Fuel");
        if (furnace.runningOnPower) {
            ImGui::Text("Power usage: %.1f/s", furnace.powerUsage);
        } else {
            ImGui::Text("Fuel: %s x%d, %.1fs remaining",
                        furnace.loadedFuelType != ItemId::None ? ItemDatabase::Get(furnace.loadedFuelType).name.c_str() : "none",
                        furnace.fuelBuffer, furnace.fuelRemaining);
        }
    }
    if (registry.any_of<PowerGeneratorComponent>(target)) {
        auto &generator = registry.get<PowerGeneratorComponent>(target);
        ImGui::Text("Type: Power Generator");
        //ImGui::Text("Status: %s", generator.isGenerating ? "Generating" : "Idle");
       // if (generator.isGenerating) ImGui::Text("Generation timer: %.1fs left", generator.generationTimer);
        ImGui::Text("Fuel: %s x%d, %.1fs remaining",
                    generator.loadedFuelType != ItemId::None ? ItemDatabase::Get(generator.loadedFuelType).name.c_str() : "none",
                    generator.fuelBuffer, generator.fuelRemaining);
    }
    if (registry.any_of<AssemblerComponent>(target)) {
        auto &assembler = registry.get<AssemblerComponent>(target);
        ImGui::Text("Type: Assembler");
        ImGui::Text("Status: %s", assembler.isCrafting ? "Crafting" : "Idle");
        ImGui::Text("Powered: %s", assembler.runningOnPower ? "Yes" : "No");
        ImGui::Checkbox("Deploy units", &assembler.deployUnits);
        if (assembler.runningOnPower) {
            ImGui::Text("Power usage: %.1f/s", assembler.powerUsage);
        } 
        if (assembler.selectedRecipeIndex >= 0) {
            auto &recipes = RecipeDatabase::GetAll();
            if (assembler.selectedRecipeIndex < (int)recipes.size()) {
                ImGui::Text("Recipe: %s", recipes[assembler.selectedRecipeIndex].name.c_str());
            }
        } else {
            ImGui::Text("Recipe: none selected");
        }
        ImGui::Separator();
        ImGui::Text("Select Recipe:");
        auto& recipes = RecipeDatabase::GetAll();
        for (int i = 0; i < (int)recipes.size(); i++) {
            ImGui::PushID(i);
            if (ImGui::Button(recipes[i].name.c_str())) {
                assembler.selectedRecipeIndex = i;
            }
            ImGui::PopID();
        }
    }

    if (registry.any_of<BeltComponent>(target)) {
        auto &belt = registry.get<BeltComponent>(target);
        ImGui::Text("Type: Belt");
        ImGui::Text("Direction: (%.0f, %.0f)", belt.direction.x, belt.direction.z);
        BeltNetwork::TileInfo info;
        if (m_Belts && m_Belts->GetTileInfo(target, info)) {
            ImGui::Text("Items on this tile: %d", info.itemsOnTile);
            ImGui::Text("Line #%d: %d tiles, %d items%s", info.lineIndex, info.lineLength, info.itemsOnLine,
                        info.compressed ? " (backed up)" : "");
            ImGui::Text("Line ends at: %s", info.sink);
        }
    }
    if (registry.any_of<InserterComponent>(target)) {
        auto &inserter = registry.get<InserterComponent>(target);
        ImGui::Text("Type: Inserter");
        ImGui::Text("Powered: %s", inserter.runningOnPower ? "Yes" : "No");
        if (inserter.runningOnPower) {
            ImGui::Text("Power usage: %.1f/s", inserter.powerUsage);
        } 
        ImGui::Text("Holding: %s", inserter.holdingItem ? ItemDatabase::Get(inserter.heldItem).name.c_str() : "Nothing");
    }

    if (registry.any_of<MachineInventoryComponent>(target)) {
        auto &inv = registry.get<MachineInventoryComponent>(target);
        ImGui::Separator();
        ImGui::Text("Inputs:");
        for (auto &slot : inv.inputs) {
            if (slot.item != ItemId::None) ImGui::Text("  %s x%d / %d", ItemDatabase::Get(slot.item).name.c_str(), slot.count, slot.capacity);
        }
        ImGui::Text("Outputs:");
        for (auto &slot : inv.outputs) {
            if (slot.item != ItemId::None) ImGui::Text("  %s x%d / %d", ItemDatabase::Get(slot.item).name.c_str(), slot.count, slot.capacity);
        }
    }

    ImGui::End();
}

void DebugUI::DrawTechTree(entt::registry &registry, entt::entity player, TechState &techState) {
    ImGui::Begin("Tech Tree");
    ImGui::Text("Tech Points: %d", techState.techPoints);
    if (ImGui::Button("Consume Tech Point from Inventory")) {
        ConsumeTechPointFromInventory(registry, player, techState);
    }
    ImGui::Separator();

    for (TechId id : TechDatabase::GetAllIds()) {
        const TechDef &def = TechDatabase::Get(id);
        bool unlocked = techState.IsUnlocked(id);
        bool canUnlock = techState.CanUnlock(id);

        ImGui::PushID(static_cast<int>(id));
        if (unlocked) {
            ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.4f, 1.0f), "[Unlocked] %s", def.name.c_str());
        } else {
            ImGui::Text("%s (cost: %d)", def.name.c_str(), def.cost);
            ImGui::TextWrapped("%s", def.description.c_str());
            ImGui::BeginDisabled(!canUnlock);
            if (ImGui::Button("Unlock")) {
                techState.TryUnlock(id);
            }
            ImGui::EndDisabled();
        }
        ImGui::Separator();
        ImGui::PopID();
    }
    ImGui::End();
}

bool DebugUI::ConsumeTechPointFromInventory(entt::registry &registry, entt::entity player, TechState &techState) {
    auto &inventory = registry.get<InventoryComponent>(player);
    for (auto &slot : inventory.slots) {
        if (slot.item == ItemId::TechPoint && slot.count > 0) {
            slot.count--;
            if (slot.count == 0) slot.item = ItemId::None;
            techState.techPoints++;
            return true;
        }
    }
    return false;
}

PauseMenuAction DebugUI::DrawPauseMenu(GameSettings &settings, bool &showOptions) {
    PauseMenuAction action = PauseMenuAction::None;

    ImGuiIO &io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(300, 280));
    ImGui::Begin("Paused", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove);

    if (ImGui::Button("Resume", ImVec2(-1, 40))) action = PauseMenuAction::Resume;
    if (ImGui::Button("Save Game", ImVec2(-1, 40))) action = PauseMenuAction::SaveGame;
    if (ImGui::Button("Options", ImVec2(-1, 40))) showOptions = true;
    if (ImGui::Button("Quit to Menu", ImVec2(-1, 40))) action = PauseMenuAction::QuitToMenu;
    if (ImGui::Button("Quit Game", ImVec2(-1, 40))) action = PauseMenuAction::QuitGame;

    ImGui::End();

    if (showOptions) {
        ImGui::Begin("Options", &showOptions);
        ImGui::SeparatorText("Graphics");
        DrawGraphicsSettings(settings);
        ImGui::End();
    }

    return action;
}
// DebugUI.h
#pragma once
#include <entt/entt.hpp>
#include "../Game/ItemDatabase.h"
#include "../Game/TechState.h"
#include "PauseMenuAction.h"
class RenderSystem;
class Camera3D;
class AudioEngine;
struct GameSettings;


class DebugUI {
public:
    void Draw(entt::registry &registry, RenderSystem *renderSystem, Camera3D *camera, GameSettings &settings, AudioEngine *audioEngine, entt::entity m_PlayerEntity, entt::entity m_InspectedEntity, ItemId &selectedItem, TechState &techState);
    PauseMenuAction DrawPauseMenu(GameSettings &settings, bool &showOptions);
    void SetBeltNetwork(const class BeltNetwork *belts) { m_Belts = belts; }   // for the belt inspector
    void SetPowerNetwork(const class PowerNetwork *power) { m_Power = power; }
    // The ground cell last clicked: what's there (ore, height, water, power, ...)
    void DrawTileInfo(entt::registry &registry, struct WorldState &world, const GameSettings &settings, const struct CursorState &cursor);

private:
    void DrawStats(entt::registry &registry);
    void DrawCrafting(entt::registry& registry, entt::entity player);
    void DrawEntityList(entt::registry& registry);
    void DrawSettingsTab(Camera3D* camera, GameSettings& settings, AudioEngine* audioEngine);
    void DrawGraphicsSettings(GameSettings& settings);
    void DrawInventory(entt::registry &registry, entt::entity player, ItemId &selectedItem); 
    bool m_ShowDemo = false;
    const class BeltNetwork *m_Belts = nullptr;
    const class PowerNetwork *m_Power = nullptr;
    void DrawPowerStatus(entt::entity target);
    bool m_RegenerateTerrainRequested = false;   // set true when user clicks "Regenerate"
    void DrawMachineInspector(entt::registry &registry, entt::entity target);
    void DrawTechTree(entt::registry &registry, entt::entity player, TechState &techState);
    bool ConsumeTechPointFromInventory(entt::registry &registry, entt::entity player, TechState &techState);

public:
    bool ConsumeRegenerateRequest() {
        bool r = m_RegenerateTerrainRequested;
        m_RegenerateTerrainRequested = false;
        return r;
    }
};
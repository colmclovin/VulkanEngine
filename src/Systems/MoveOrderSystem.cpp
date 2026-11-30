#include "MoveOrderSystem.h"
#include "../Components/Components.h"
#include "../Utils/GpuNoiseMatch.h"


void MoveOrderSystem::Update(entt::registry& registry, float deltaTime, const TerrainSettings& settings) {
    auto view = registry.view<TransformComponent, MoveOrderComponent>();
    for (auto entity : view) {
        auto& transform = view.get<TransformComponent>(entity);
        auto& order = view.get<MoveOrderComponent>(entity);

        glm::vec3 toTarget = order.targetPosition - transform.Position;
        toTarget.y = 0.0f;   // ignore height difference for movement direction
        float dist = glm::length(toTarget);

        const float ARRIVE_THRESHOLD = 0.5f;
        if (dist < ARRIVE_THRESHOLD) {
            registry.remove<MoveOrderComponent>(entity);
            continue;
        }

        glm::vec3 moveDir = glm::normalize(toTarget);
        float speed = 10.0f;
        if (auto *cs = registry.try_get<CombatStatsComponent>(entity)) speed = cs->moveSpeed;
        if (GpuNoiseMatch::IsWading(transform.Position.x, transform.Position.z, transform.Position.y, static_cast<float>(settings.seed)))
            speed *= GpuNoiseMatch::WATER_MOVE_SPEED_MULTIPLIER;
        float step = speed * deltaTime;
        bool arrived = dist <= std::max(step, ARRIVE_THRESHOLD);
        if (arrived) {
            transform.Position.x = order.targetPosition.x;
            transform.Position.z = order.targetPosition.z;
            registry.remove<MoveOrderComponent>(entity);
        } else {
            transform.Position += moveDir * step;
        }
        // Follow the ground every step (moveDir is flat, so without this units glide at their start height)
        transform.Position.y = GpuNoiseMatch::SampleSurfaceHeight(transform.Position.x, transform.Position.z,
                                                                  static_cast<float>(settings.seed));
    }
}
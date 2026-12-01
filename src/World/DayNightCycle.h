#pragma once
#include <glm/glm.hpp>

class DayNightCycle {
public:
	void Update(float deltaTime);
	// shadowMapResolution: used to snap the shadow map to whole texels so shadow edges don't shimmer as the focus moves
	glm::mat4 GetLightSpaceMatrix(glm::vec3 focusPoint, float orthoSize = 500.0f, float nearPlane = 1.0f, float farPlane = 200.0f,
	                              float shadowMapResolution = 2048.0f) const;
	glm::vec3 GetSunDirection() const;
	glm::vec3 GetSunColor() const;
	float GetAmbientIntensity() const;
	float GetTimeOfDay() const { return m_TimeOfDay; }   // 0.0 - 1.0, 0 = midnight, 0.5 = noon

	float dayLengthSeconds = 60.0f;   // how long a full day takes in real seconds — tune to taste

private:
	float m_TimeOfDay = 0.25f;   // start at sunrise-ish
};

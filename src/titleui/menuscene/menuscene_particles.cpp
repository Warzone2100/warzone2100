// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

	Warzone 2100 is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	Additional terms under Section 7 of the GNU General Public License
	version 3 apply to this file: version 1.0 of the Warzone 2100
	additional terms, or (at your option) any later version, as published
	by the Warzone 2100 Project. They are provided in COPYING.SECTION7 in
	the top-level directory of the source distribution. This notice must
	be kept intact.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100. If not, see <https://www.gnu.org/licenses/>.
*/
/** @file menuscene_particles.cpp
 * The studio's particle kinds: how each moves, fades and draws (see menuscene_studio.h).
 */

#include "menuscene_studio.h"

#include <algorithm>
#include <cmath>

namespace menuscene
{

const ParticleStyle& particleStyle(ParticleKind kind)
{
	static const ParticleStyle dust = [] {
		ParticleStyle s;
		s.motion = ParticleStyle::Motion::Swirl;
		s.fade = ParticleStyle::Fade::Sine;
		s.ambientScaled = true;
		s.ceiling = true;
		s.keyLit = true;
		return s;
	}();
	static const ParticleStyle spark = [] {
		ParticleStyle s;
		s.motion = ParticleStyle::Motion::Ballistic;
		s.fade = ParticleStyle::Fade::Quadratic;
		s.stretch = true;
		return s;
	}();
	static const ParticleStyle weldSpark = [] {
		ParticleStyle s = spark;
		s.cools = true;
		return s;
	}();
	static const ParticleStyle smoke = [] {
		ParticleStyle s;
		s.motion = ParticleStyle::Motion::Rise;
		s.fade = ParticleStyle::Fade::SmokePuff;
		s.alphaBlended = true;
		return s;
	}();
	static const ParticleStyle gust = [] {
		ParticleStyle s;
		s.motion = ParticleStyle::Motion::Drag;
		s.fade = ParticleStyle::Fade::Sine;
		return s;
	}();
	static const ParticleStyle confetti = [] {
		ParticleStyle s;
		s.motion = ParticleStyle::Motion::Flutter;
		s.fade = ParticleStyle::Fade::Hold;
		s.alphaBlended = true;
		s.shape = ParticleStyle::Shape::Paper;
		s.sway = 7.f;
		return s;
	}();
	static const ParticleStyle petal = [] {
		ParticleStyle s = confetti;
		s.shape = ParticleStyle::Shape::Oval;
		s.sway = 16.f;
		return s;
	}();
	static const ParticleStyle firework = [] {
		ParticleStyle s;
		s.motion = ParticleStyle::Motion::Burst;
		s.fade = ParticleStyle::Fade::Quadratic;
		s.stretch = true;
		s.twinkle = true;
		return s;
	}();
	switch (kind)
	{
	case ParticleKind::Confetti: return confetti;
	case ParticleKind::Petal: return petal;
	case ParticleKind::Firework: return firework;
	case ParticleKind::Gust: return gust;
	case ParticleKind::Dust: return dust;
	case ParticleKind::Spark: return spark;
	case ParticleKind::WeldSpark: return weldSpark;
	case ParticleKind::Smoke: return smoke;
	}
	return dust;
}

float particleFade(const ParticleStyle& style, float t)
{
	switch (style.fade)
	{
	case ParticleStyle::Fade::Quadratic: return (1.f - t) * (1.f - t);
	case ParticleStyle::Fade::Hold: return std::min(std::min(1.f, t * 20.f), std::clamp((1.f - t) * 4.f, 0.f, 1.f));
	case ParticleStyle::Fade::SmokePuff: return std::sin(std::sqrt(t) * 3.1415926f);
	case ParticleStyle::Fade::Sine: break;
	}
	return std::sin(t * 3.1415926f);
}

void studioUpdateParticles(std::vector<Particle>& particles, double now, float dt, float ceiling)
{
	for (auto& p : particles)
	{
		p.age += dt;
		switch (particleStyle(p.kind).motion)
		{
		case ParticleStyle::Motion::Ballistic:
			p.vel.y -= 210.f * dt;
			p.pos += p.vel * dt;
			if (p.pos.y < 0.f)
			{
				// Bounces on the floor
				p.pos.y = 0.f;
				p.vel.y *= -0.35f;
				p.vel.x *= 0.6f;
				p.vel.z *= 0.6f;
			}
			break;
		case ParticleStyle::Motion::Rise:
		{
			// Rises, slows, spreads and drifts a little
			p.vel *= std::exp(-0.35f * dt);
			p.vel.x += std::sin(static_cast<float>(now) * 0.4f + p.pos.y * 0.03f) * 2.f * dt;
			p.pos += p.vel * dt;
			p.size += p.growth * dt;
			break;
		}
		case ParticleStyle::Motion::Drag:
			// Blown out, slowing quickly, rising a little
			p.vel *= std::exp(-2.4f * dt);
			p.pos += p.vel * dt;
			break;
		case ParticleStyle::Motion::Flutter:
		{
			// Falls at its own pace (its velocity), swaying and tumbling
			const ParticleStyle& style = particleStyle(p.kind);
			p.phase += p.phaseRate * dt;
			const glm::vec3 sway(std::cos(p.phase * 0.5f + p.size), 0.f, 0.6f * std::sin(p.phase * 0.37f));
			p.pos += (p.vel + sway * style.sway) * dt;
			break;
		}
		case ParticleStyle::Motion::Burst:
			// Bursts out, slows quickly in the air, and droops
			p.vel *= std::exp(-1.5f * dt);
			p.vel.y -= 28.f * dt;
			p.pos += p.vel * dt;
			break;
		case ParticleStyle::Motion::Swirl:
		{
			// A gentle swirl
			const float swirl = std::sin(static_cast<float>(now) * 0.3f + p.pos.y * 0.02f);
			p.pos += (p.vel + glm::vec3(swirl * 2.f, 0.f, -swirl * 1.5f)) * dt;
			break;
		}
		}
	}
	particles.erase(std::remove_if(particles.begin(), particles.end(), [&](const Particle& p) {
		const ParticleStyle& style = particleStyle(p.kind);
		return p.age >= p.life || (style.ceiling && p.pos.y > ceiling) || (style.motion == ParticleStyle::Motion::Flutter && p.pos.y < -1.f);
	}), particles.end());
}

} // namespace menuscene

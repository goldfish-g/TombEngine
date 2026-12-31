#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

#include <SimpleMath.h>

namespace TEN::Renderer::Graphics
{
	// What a picture covers: how opaque it is at evenly spread points.
	struct PictureSurface
	{
		static constexpr auto SAMPLE_COUNT = 33; // Along each side. The outer ones lie at its edges.

		bool IsPlain = false; // Of one colour.
		std::vector<unsigned char> Alphas = {}; // In rows. Empty if all of it is opaque.

		// Position in fractions of the picture.
		float GetAlpha(const DirectX::SimpleMath::Vector2& pos) const
		{
			if (Alphas.empty())
				return 1.0f;

			int x = std::clamp((int)round(pos.x * (SAMPLE_COUNT - 1)), 0, SAMPLE_COUNT - 1);
			int y = std::clamp((int)round(pos.y * (SAMPLE_COUNT - 1)), 0, SAMPLE_COUNT - 1);
			return (Alphas[(y * SAMPLE_COUNT) + x] / 255.0f);
		}
	};
}

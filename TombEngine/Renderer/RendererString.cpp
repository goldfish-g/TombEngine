#include "framework.h"
#include "Renderer/Renderer.h"

#include "Scripting/Include/Flow/ScriptInterfaceFlowHandler.h"
#include "Specific/trutils.h"

using namespace TEN::Utils;

namespace TEN::Renderer
{
	void Renderer::AddDebugString(const std::string& string, const Vector2& pos, const Color& color, float scale, RendererDebugPage page)
	{
		constexpr auto FLAGS = (int)PrintStringFlags::Outline | (int)PrintStringFlags::Center;

		if (_isLocked)
			return;

		if (!DebugMode || (_debugPage != page && page != RendererDebugPage::None))
			return;

		AddString(string, pos, color, scale, FLAGS);
	}

	void Renderer::AddString(int x, int y, const std::string& string, unsigned int color, int flags)
	{
		AddString(string, Vector2(x, y), Color(color), std::max(0.1f, g_GameFlow->GetSettings()->UI.SystemTextScale), flags);
	}

	void Renderer::AddString(const std::string& string, const Vector2& pos, const Color& color, float scale, int flags)
	{
		AddString(string, pos, Vector2::Zero, Color(color), scale, flags);
	}

	void Renderer::AddString(const std::string& string, const Vector2& pos, const Vector2& area, const Color& color, float scale, int flags)
	{
		AddString(string, pos, pos, area, color, scale, flags);
	}

	// Lines of a string, wrapped to a width in pixels if there is one.
	std::vector<std::string> Renderer::GetStringLines(const std::string& string, float width, float stringScale) const
	{
		if (width <= 0.0f)
			return SplitString(string);

		float spaceWidth = Vector3(_gameFont->MeasureString(" ")).x * stringScale;
		auto stringLines = std::vector<std::string>{};

		// Split the string into native lines first.
		for (const auto& inputLine : SplitString(string))
		{
			if (inputLine.empty())
			{
				// Preserve empty lines.
				stringLines.push_back("");
				continue;
			}

			std::string currentLine;
			float currentLineWidth = 0.0f;

			for (const auto& word : SplitWords(inputLine))
			{
				float wordWidth = Vector3(_gameFont->MeasureString(word)).x * stringScale;

				if (!currentLine.empty() && (currentLineWidth + wordWidth + spaceWidth > width))
				{
					stringLines.push_back(currentLine);
					currentLine.clear();
					currentLineWidth = 0.0f;
				}

				if (!currentLine.empty())
				{
					currentLine += " ";
					currentLineWidth += spaceWidth;
				}

				currentLine += word;
				currentLineWidth += wordWidth;
			}

			if (!currentLine.empty())
				stringLines.push_back(currentLine);
		}

		return stringLines;
	}

	// Where the lines of a string come to lie, in pixels, as AddString places them.
	std::vector<Vector4> Renderer::GetStringLineRects(const std::string& string, const Vector2& pos, const Vector2& area, float scale, int flags) const
	{
		auto rects = std::vector<Vector4>{};
		if (string.empty())
			return rects;

		try
		{
			auto factor = GetScreenResolution().ToVector2() / DISPLAY_SPACE_RES;
			float fontSpacing = _gameFont->GetLineSpacing();
			float stringScale = ((factor.x * DISPLAY_SPACE_RES.x > factor.y * DISPLAY_SPACE_RES.y) ? factor.y : factor.x) * (REFERENCE_FONT_SIZE / fontSpacing) * scale;
			float maxHeight = area.y * factor.y;

			float height = 0.0f;
			for (const auto& line : GetStringLines(string, area.x * factor.x, stringScale))
			{
				auto size = line.empty() ? Vector2(0.0f, fontSpacing * stringScale) : Vector2(_gameFont->MeasureString(line)) * stringScale;
				if (maxHeight > 0.0f && (height + size.y) > maxHeight)
					break;

				float left = pos.x * factor.x;
				if (flags & (int)PrintStringFlags::Center)
					left -= size.x / 2.0f;
				else if (flags & (int)PrintStringFlags::Right)
					left -= size.x;
				else if (!line.empty())
					left += _gameFont->FindGlyph(line.at(0)).XAdvance * stringScale;

				rects.push_back(Vector4(left, height, left + size.x, height + size.y));
				height += size.y;
			}

			float top = pos.y * factor.y;
			if (flags & (int)PrintStringFlags::VerticalBottom)
				top -= height;
			else if (flags & (int)PrintStringFlags::VerticalCenter)
				top -= height / 2.0f;

			for (auto& rect : rects)
			{
				rect.y += top;
				rect.w += top;
			}
		}
		catch (std::exception& ex)
		{
			// AddString reports it.
			rects.clear();
		}

		return rects;
	}

	void Renderer::AddString(const std::string& string, const Vector2& pos, const Vector2& prevPos, const Vector2& area, const Color& color, float scale, int flags)
	{
		if (_isLocked)
			return;

		if (string.empty())
			return;

		try
		{
			auto screenRes = GetScreenResolution();
			auto factor = Vector2(screenRes.x / DISPLAY_SPACE_RES.x, screenRes.y / DISPLAY_SPACE_RES.y);
			float uiScale = (screenRes.x > screenRes.y) ? factor.y : factor.x;
			float fontSpacing = _gameFont->GetLineSpacing();
			float fontScale = REFERENCE_FONT_SIZE / fontSpacing;
			float stringScale = (uiScale * fontScale) * scale;

			auto stringLines = GetStringLines(string, area.x * factor.x, stringScale);

			// Calculate total height for vertical centering.
			float totalHeight = 0.0f;
			for (const auto& line : stringLines)
			{
				if (line.empty())
					totalHeight += fontSpacing * stringScale;
				else
					totalHeight += Vector2(_gameFont->MeasureString(line)).y * stringScale;
			}

			// Calculate maximum textbox height.
			float maxHeight = (area.y > 0.0f) ? area.y * factor.y : 0.0f;
			if (maxHeight > 0.0f && totalHeight > maxHeight)
				totalHeight = maxHeight;

			// Compute vertical offset based on alignment flags.
			float yBase = pos.y * factor.y;
			float yBasePrev = prevPos.y * factor.y;

			if (flags & (int)PrintStringFlags::VerticalBottom)
			{
				yBase -= totalHeight;
				yBasePrev -= totalHeight;
			}
			else if (flags & (int)PrintStringFlags::VerticalCenter)
			{
				yBase -= totalHeight / 2.0f;
				yBasePrev -= totalHeight / 2.0f;
			}

			float yOffset = 0.0f;
			for (const auto& line : stringLines)
			{
				// Prepare structure for renderer.
				RendererStringToDraw rString;
				rString.String = line;
				rString.Flags = flags;
				rString.Position = Vector2::Zero;
				rString.Color = color;
				rString.Scale = stringScale;

				// Measure string.
				auto stringSize = line.empty() ? Vector2(0, fontSpacing * rString.Scale) : Vector2(_gameFont->MeasureString(line)) * rString.Scale;

				// If height clipping enabled, stop drawing when exceeding maxHeight.
				if (maxHeight > 0.0f && (yOffset + stringSize.y) > maxHeight)
					break;

				// X position.
				if (flags & (int)PrintStringFlags::Center)
				{
					rString.Position.x = (pos.x * factor.x) - (stringSize.x / 2.0f);
					rString.PrevPosition.x = (prevPos.x * factor.x) - (stringSize.x / 2.0f);
				}
				else if (flags & (int)PrintStringFlags::Right)
				{
					rString.Position.x = (pos.x * factor.x) - stringSize.x;
					rString.PrevPosition.x = (prevPos.x * factor.x) - stringSize.x;
				}
				else
				{
					// Calculate indentation to account for string scaling.
					auto indent = line.empty() ? 0 : _gameFont->FindGlyph(line.at(0)).XAdvance * rString.Scale;

					rString.Position.x = pos.x * factor.x + indent;
					rString.PrevPosition.x = prevPos.x * factor.x + indent;
				}

				// Y position.
				rString.Position.y = yBase + yOffset;
				rString.PrevPosition.y = yBasePrev + yOffset;

				// Blink the string, if flag is set.
				if (flags & (int)PrintStringFlags::Blink)
					rString.Color *= _blinkColorValue;

				// Advance vertical offset and add current substring.
				yOffset += stringSize.y;
				_stringsToDraw.push_back(rString);
			}
		}
		catch (std::exception& ex)
		{
			TENLog(std::string("Unable to process string: '") + string + "'. Exception: " + std::string(ex.what()), LogLevel::Error);
		}
	}

	void Renderer::DrawAllStrings()
	{
		if (_stringsToDraw.empty())
			return;

		SetBlendMode(BlendMode::AlphaBlend);

		float shadowOffset = 1.5f / (REFERENCE_FONT_SIZE / _gameFont->GetLineSpacing());
		auto shadowColor = (Vector4)g_GameFlow->GetSettings()->UI.ShadowTextColor;

		_spriteBatch->Begin(SpriteSortingMode::Deferred, BlendMode::PremultipliedAlphaBlend);

		for (const auto& rString : _stringsToDraw)
		{
			auto drawPos = Vector2::Lerp(rString.PrevPosition, rString.Position, GetInterpolationFactor(true));

			// Draw shadow.
			if (rString.Flags & (int)PrintStringFlags::Outline)
			{
				_gameFont->DrawString(
					_spriteBatch.get(), rString.String,
					Vector2(drawPos.x + shadowOffset * rString.Scale, drawPos.y + shadowOffset * rString.Scale),
					(shadowColor * rString.Color.w * shadowColor.w) * ScreenFadeCurrent,
					0.0f, Vector2::Zero, rString.Scale);
			}

			// Draw string.
			_gameFont->DrawString(
				_spriteBatch.get(), rString.String,
				Vector2(drawPos.x, drawPos.y),
				(rString.Color * rString.Color.w) * ScreenFadeCurrent,
				0.0f, Vector2::Zero, rString.Scale);
		}

		_spriteBatch->End();
	}
}

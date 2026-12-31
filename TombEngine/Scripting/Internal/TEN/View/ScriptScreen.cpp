#include "framework.h"
#include "Scripting/Internal/TEN/View/ScriptScreen.h"

#include "Renderer/Renderer.h"
#include "Scripting/Include/Strings/ScriptInterfaceStringsHandler.h"
#include "Specific/configuration.h"
#include "Specific/Input/TouchControls.h"

#ifdef SDL_PLATFORM_EMSCRIPTEN
	#include "Specific/Platform/Web/CanvasWeb.h"
#endif

using namespace TEN::Effects::DisplaySprite;
using namespace TEN::Input;
using TEN::Renderer::g_Renderer;
using TEN::Renderer::Graphics::PictureSurface;

namespace TEN::Scripting::ScriptScreen
{
	constexpr auto REFERENCE_SIZE	= Vector2(1920.0f, 1080.0f);
	constexpr auto REFERENCE_ASPECT = REFERENCE_SIZE.x / REFERENCE_SIZE.y;

	// Shapes from 16:10 to 16:9 need no frame.
	constexpr auto UNFRAMED_ASPECT_MIN = 1.59f;
	constexpr auto UNFRAMED_ASPECT_MAX = 1.79f;

	// On a screen narrower than 16:9, small pictures can come closer to each other.
	constexpr auto NARROW_ASPECT_MAX = 1.77f;

	constexpr auto WHOLE_SCREEN = Vector4(0.0f, 0.0f, 1.0f, 1.0f);

	constexpr auto EDGE_TOLERANCE = 0.005f; // Of the screen.
	constexpr auto TEXT_MARGIN	  = 0.01f;	// Of the screen's width.

	// A picture hides the game if less than a tenth of it can be seen through.
	constexpr auto HIDING_OPACITY = 0.9f;

	// A picture is seen at an edge of the screen if a quarter of its points there are more than faint.
	constexpr auto SEEN_ALPHA	   = 0.125f;
	constexpr auto SEEN_EDGE_SHARE = 0.25f;

	// A box is at least that wide and high, in fractions of a 16:9 screen. The bar behind a line of a menu is no box.
	constexpr auto BOX_SIZE_MIN = 0.25f;

	// Small pictures and texts closer than that on the reference screen belong together. In its pixels.
	constexpr auto GROUP_MARGIN	   = REFERENCE_SIZE.x * TEXT_MARGIN;
	constexpr auto GROUP_TOLERANCE = REFERENCE_SIZE.y * EDGE_TOLERANCE;

	// Game frames a picture that fades in takes from covering the screen to its frame, or back while it fades out.
	// All else scripts draw goes with it.
	constexpr auto FRAME_TIME = FPS / 3;

	enum class PictureKind
	{
		Part,	 // Lies on a part of the screen.
		Overlay, // Covers the screen, and the game is seen through it.
		Sheet,	 // The same, but empty at the edges of the screen: a box of text on a transparent picture.
		Cover	 // Covers the screen and hides the game, unless the script fades it.
	};

	// Edges of a picture in fractions of the screen, and the place it is set at.
	struct PictureEdges
	{
		float Left	 = 0.0f;
		float Top	 = 0.0f;
		float Right	 = 0.0f;
		float Bottom = 0.0f;

		Vector2 Anchor = Vector2::Zero;
	};

	// A picture on a part of the screen. What lies on it on a 16:9 screen, smaller pictures and texts, does
	// so on this one.
	struct Box
	{
		PictureEdges Edges = {};			// On a 16:9 screen.
		Vector4		 Area  = Vector4::Zero; // Edges of the 16:9 screen that has the box where it lies here.

		// The picture.
		GAME_OBJECT_ID ObjectID = GAME_OBJECT_ID::ID_NO_OBJECT;
		int			   SpriteID = 0;
		PictureKind	   Kind		= PictureKind::Part;
	};

	struct Text
	{
		std::string String	  = {};
		Vector2		Position  = Vector2::Zero; // Display space.
		Vector2		Area	  = Vector2::Zero;
		Color		TextColor = Color();
		float		Scale	  = 1.0f;
		int			Flags	  = 0;
		bool		IsOnBox	  = false;

		std::vector<Vector4> Lines = {}; // Left, top, right, bottom in pixels.
	};

	// A small picture or a text that lies on no box.
	struct Element
	{
		Vector2		   Position = Vector2::Zero; // In fractions of the screen.
		bool		   IsText	= false;
		GAME_OBJECT_ID ObjectID = GAME_OBJECT_ID::ID_NO_OBJECT;
		int			   SpriteID = 0;

		// Left, top, right, bottom: on the reference screen in its pixels, and here in pixels letters are as large in.
		Vector4 ReferenceEdges = Vector4::Zero;
		Vector4 Edges		   = Vector4::Zero;
	};

	// Small pictures, and texts beside them, that would come too close to each other on this screen. They lie as they
	// do on a 16:9 screen.
	struct Group
	{
		std::vector<Element> Elements = {};
		Vector4				 Area	  = Vector4::Zero; // Edges of that 16:9 screen, which may reach over this one.
	};

	static auto Texts	= std::vector<Text>{};
	static auto Boxes	= std::vector<Box>{}; // The largest first.
	static auto Panels	= std::vector<Vector4>{}; // What lies at them is in no group. Edges on the reference screen, in its pixels.

	static auto Groups			= std::vector<Group>{};
	static bool AreGroupsFinal	= false; // While nothing on the screen changes.
	static auto GroupScreenSize = Vector2::Zero;
	static auto TextElements	= std::vector<Element>{};
	static bool IsMeasuring		= false; // Texts are only looked at, not drawn.
	static auto PrevElements	= std::vector<Element>{};
	static auto AnchorPositions = std::vector<Vector2>{}; // Of pictures a script asked the corners of in this frame.

	static auto	 Cover		= std::optional<DisplaySprite>{}; // The picture that hides the game, or would if it were not faded.
	static float FrameShare = 0.0f;							  // How far it has come from covering the screen to its frame.

	static Vector2 GetRealSize()
	{
		return Vector2(g_Configuration.ScreenWidth, g_Configuration.ScreenHeight);
	}

	// Of an area given by its edges: left, top, right and bottom.
	static Vector2 GetSize(const Vector4& area)
	{
		return Vector2(area.z - area.x, area.w - area.y);
	}

	// Letters grow with the height of a screen, or with the width of one that stands upright.
	static float GetLetterScale(const Vector2& screenSize)
	{
		return ((screenSize.x > screenSize.y) ? (screenSize.y / DISPLAY_SPACE_RES.y) : (screenSize.x / DISPLAY_SPACE_RES.x));
	}

	bool IsHandheld()
	{
#ifdef SDL_PLATFORM_EMSCRIPTEN
		return TEN::Platform::IsHandheld();
#else
		return false;
#endif
	}

	bool TestFrameNeed()
	{
		auto screenSize = GetRealSize();
		float aspect = screenSize.x / screenSize.y;
		return (IsHandheld() && (aspect < UNFRAMED_ASPECT_MIN || aspect > UNFRAMED_ASPECT_MAX));
	}

	// Edges of the largest 16:9 area in fractions of the screen. It lies in the middle, or higher where the
	// touch buttons at the bottom would lie on it. Those at the top stay on the black.
	static Vector4 GetFrame()
	{
		auto screenSize = GetRealSize();
		auto size = (screenSize.x > (screenSize.y * REFERENCE_ASPECT)) ?
			Vector2(screenSize.y * REFERENCE_ASPECT, screenSize.y) :
			Vector2(screenSize.x, screenSize.x / REFERENCE_ASPECT);
		auto start = (screenSize - size) / 2.0f;

		auto freeRows = GetTouchFreeRows();
		if (freeRows.has_value())
			start.y = std::min(start.y, std::max(freeRows->x, freeRows->y - size.y));

		start = Vector2(floor(start.x), floor(start.y)) / screenSize;
		size = size / screenSize;
		return Vector4(start.x, start.y, start.x + size.x, start.y + size.y);
	}

	// Edges of the area scripts draw in: the screen or that of a picture, the frame, or one on the way to it.
	static Vector4 GetArea(const Vector4& unframedArea = WHOLE_SCREEN)
	{
		return ((FrameShare > 0.0f) ? Vector4::Lerp(unframedArea, GetFrame(), FrameShare) : unframedArea);
	}

	static float GetAreaLetterScale(const Vector4& unframedArea = WHOLE_SCREEN)
	{
		auto screenSize = GetRealSize();
		float letterScale = GetLetterScale(GetSize(unframedArea) * screenSize);
		return ((FrameShare > 0.0f) ? Lerp(letterScale, GetLetterScale(GetSize(GetFrame()) * screenSize), FrameShare) : letterScale);
	}

	Vector2 GetSize()
	{
		if (FrameShare >= 1.0f)
			return REFERENCE_SIZE;

		// Letters are as large in these pixels as on the reference screen, so lines break at the same words.
		return ((GetSize(GetArea()) * GetRealSize()) * (GetLetterScale(REFERENCE_SIZE) / GetAreaLetterScale()));
	}

	static PictureEdges GetEdges(const DisplaySprite& displaySprite, const DisplaySpriteLayoutData& layout)
	{
		// A turned picture reaches farther.
		float angle = TO_RAD(displaySprite.Orientation);
		auto share = Vector2(abs(cos(angle)), abs(sin(angle)));
		auto size = Vector2((layout.HalfSize.x * share.x) + (layout.HalfSize.y * share.y), (layout.HalfSize.y * share.x) + (layout.HalfSize.x * share.y));

		auto center = (displaySprite.Position + layout.Offset) / DISPLAY_SPACE_RES;
		auto halfSize = (size * layout.AspectCorrection) / DISPLAY_SPACE_RES;
		return PictureEdges
		{
			center.x - halfSize.x, center.y - halfSize.y, center.x + halfSize.x, center.y + halfSize.y,
			displaySprite.Position / DISPLAY_SPACE_RES
		};
	}

	static DisplaySpriteLayoutData GetReferenceLayout(const DisplaySprite& displaySprite, float spriteAspect)
	{
		return CalculateDisplaySpriteLayout(
			spriteAspect, displaySprite.Scale, displaySprite.Orientation, displaySprite.AlignMode, displaySprite.ScaleMode,
			REFERENCE_ASPECT, REFERENCE_ASPECT / DISPLAY_SPACE_ASPECT);
	}

	static PictureKind GetPictureKind(const DisplaySprite& displaySprite, const PictureEdges& edges)
	{
		constexpr auto SAMPLE_COUNT = PictureSurface::SAMPLE_COUNT;

		bool isCovering = (displaySprite.Orientation == 0 &&
						   edges.Left <= EDGE_TOLERANCE && edges.Right >= (1.0f - EDGE_TOLERANCE) &&
						   edges.Top <= EDGE_TOLERANCE && edges.Bottom >= (1.0f - EDGE_TOLERANCE));
		if (!isCovering)
			return PictureKind::Part;

		// All others add light to the game or take some from it.
		if (displaySprite.BlendMode != BlendMode::Opaque && displaySprite.BlendMode != BlendMode::AlphaTest && displaySprite.BlendMode != BlendMode::AlphaBlend)
			return PictureKind::Overlay;

		// Of a single colour.
		const auto* surface = g_Renderer.GetPictureSurface(displaySprite.ObjectID, displaySprite.SpriteID);
		if ((surface != nullptr && surface->IsPlain) || (displaySprite.Color.x <= 0.0f && displaySprite.Color.y <= 0.0f && displaySprite.Color.z <= 0.0f))
			return PictureKind::Overlay;

		// A film has no holes.
		if (surface == nullptr || displaySprite.BlendMode == BlendMode::Opaque)
			return PictureKind::Cover;

		// Looked at where it lies on the screen, which may be a part of it.
		float opacity = 0.0f;
		auto seenCounts = std::array<int, 4>{}; // Left, top, right and bottom.
		for (int i = 0; i < SAMPLE_COUNT; i++)
		{
			for (int j = 0; j < SAMPLE_COUNT; j++)
			{
				auto screenPos = Vector2(j, i) / (float)(SAMPLE_COUNT - 1);
				float alpha = surface->GetAlpha(Vector2(
					(screenPos.x - edges.Left) / (edges.Right - edges.Left),
					(screenPos.y - edges.Top) / (edges.Bottom - edges.Top)));

				opacity += alpha;
				if (alpha < SEEN_ALPHA)
					continue;

				seenCounts[0] += (j == 0);
				seenCounts[1] += (i == 0);
				seenCounts[2] += (j == (SAMPLE_COUNT - 1));
				seenCounts[3] += (i == (SAMPLE_COUNT - 1));
			}
		}

		if ((opacity / (SAMPLE_COUNT * SAMPLE_COUNT)) >= HIDING_OPACITY)
			return PictureKind::Cover;

		// Seen at two edges across from each other, it would end in the middle of a larger screen.
		constexpr auto SEEN_COUNT = (int)(SAMPLE_COUNT * SEEN_EDGE_SHARE);
		bool isSeenAcross = (seenCounts[0] >= SEEN_COUNT && seenCounts[2] >= SEEN_COUNT);
		bool isSeenDown = (seenCounts[1] >= SEEN_COUNT && seenCounts[3] >= SEEN_COUNT);
		return ((isSeenAcross || isSeenDown) ? PictureKind::Overlay : PictureKind::Sheet);
	}

	static float GetOpacity(const DisplaySprite& displaySprite)
	{
		return ((displaySprite.BlendMode == BlendMode::AlphaBlend) ? std::clamp(displaySprite.Color.w, 0.0f, 1.0f) : 1.0f);
	}

	// Layout of a picture in a 16:9 area of the screen.
	static DisplaySpriteLayoutData GetAreaLayout(const Vector2& pos, DisplaySpriteLayoutData referenceLayout, const Vector4& area)
	{
		auto start = Vector2(area.x, area.y) * DISPLAY_SPACE_RES;
		auto share = GetSize(area);

		referenceLayout.Offset = (start + ((pos + referenceLayout.Offset) * share)) - pos;
		referenceLayout.AspectCorrection *= share;
		return referenceLayout;
	}

	// How often the way from the anchor to an edge of the picture fits in the way to that edge of the screen.
	static std::array<float, 4> GetEdgeRatios(const PictureEdges& edges)
	{
		auto getRatio = [](float anchor, float edge, float screenEdge)
		{
			float distance = abs(edge - anchor);
			return ((distance > EPSILON) ? (abs(screenEdge - anchor) / distance) : 1.0f);
		};

		return
		{
			getRatio(edges.Anchor.x, edges.Left, 0.0f),
			getRatio(edges.Anchor.y, edges.Top, 0.0f),
			getRatio(edges.Anchor.x, edges.Right, 1.0f),
			getRatio(edges.Anchor.y, edges.Bottom, 1.0f)
		};
	}

	// Layout as the script asks for it.
	static DisplaySpriteLayoutData GetPlainLayout(const DisplaySprite& displaySprite, float spriteAspect)
	{
		auto screenSize = GetRealSize();
		float screenAspect = screenSize.x / screenSize.y;
		return CalculateDisplaySpriteLayout(
			spriteAspect, displaySprite.Scale, displaySprite.Orientation, displaySprite.AlignMode, displaySprite.ScaleMode,
			screenAspect, screenAspect / DISPLAY_SPACE_ASPECT);
	}

	// Layout on a screen the game fills.
	static DisplaySpriteLayoutData GetUnframedLayout(const DisplaySprite& displaySprite, float spriteAspect, PictureKind kind)
	{
		auto referenceLayout = GetReferenceLayout(displaySprite, spriteAspect);
		if (kind == PictureKind::Sheet)
			return GetAreaLayout(displaySprite.Position, referenceLayout, GetFrame());

		auto screenSize = GetRealSize();
		float screenAspect = screenSize.x / screenSize.y;
		auto layout = GetPlainLayout(displaySprite, spriteAspect);

		// A stretched picture has the same share of every screen.
		if (displaySprite.ScaleMode == DisplaySpriteScaleMode::Stretch)
			return layout;

		auto reference = GetEdges(displaySprite, referenceLayout);
		auto edges = GetEdges(displaySprite, layout);
		auto ratios = GetEdgeRatios(edges);

		// One that covers the screen grows until it does here.
		float ratio = 1.0f;
		if (kind != PictureKind::Part)
		{
			ratio = std::max(ratio, *std::max_element(ratios.begin(), ratios.end()));
			layout.HalfSize *= ratio;
			layout.Offset *= ratio;
			return layout;
		}

		bool isAtLeft	= (reference.Left <= EDGE_TOLERANCE);
		bool isAtTop	= (reference.Top <= EDGE_TOLERANCE);
		bool isAtRight	= (reference.Right >= (1.0f - EDGE_TOLERANCE));
		bool isAtBottom = (reference.Bottom >= (1.0f - EDGE_TOLERANCE));

		// A bar along the top or the bottom, from side to side, keeps its share of the screen. The display
		// space is stretched over the screen, so that is the same layout.
		if (displaySprite.Orientation == 0 && isAtLeft && isAtRight && (isAtTop || isAtBottom))
			return referenceLayout;

		// Any other is as large on a wider screen as on a 16:9 one of its height.
		float widthShare = REFERENCE_ASPECT / screenAspect;
		if (widthShare < 1.0f && !(isAtLeft && isAtRight))
		{
			layout = referenceLayout;
			layout.AspectCorrection.x *= widthShare;
			layout.Offset.x *= widthShare;
			return layout;
		}

		// One that lies whole on it does so here.
		if (reference.Left >= -EDGE_TOLERANCE && reference.Top >= -EDGE_TOLERANCE &&
			reference.Right <= (1.0f + EDGE_TOLERANCE) && reference.Bottom <= (1.0f + EDGE_TOLERANCE))
		{
			if (edges.Left < -EDGE_TOLERANCE)
				ratio = std::min(ratio, ratios[0]);
			if (edges.Top < -EDGE_TOLERANCE)
				ratio = std::min(ratio, ratios[1]);
			if (edges.Right > (1.0f + EDGE_TOLERANCE))
				ratio = std::min(ratio, ratios[2]);
			if (edges.Bottom > (1.0f + EDGE_TOLERANCE))
				ratio = std::min(ratio, ratios[3]);
		}

		layout.HalfSize *= ratio;
		layout.Offset *= ratio;
		return layout;
	}

	static bool TestLarge(const PictureEdges& edges)
	{
		return ((edges.Right - edges.Left) >= BOX_SIZE_MIN && (edges.Bottom - edges.Top) >= BOX_SIZE_MIN);
	}

	static Vector4 GetReferenceEdges(const PictureEdges& edges)
	{
		return (Vector4(edges.Left, edges.Top, edges.Right, edges.Bottom) * Vector4(REFERENCE_SIZE.x, REFERENCE_SIZE.y, REFERENCE_SIZE.x, REFERENCE_SIZE.y));
	}

	static float GetExtent(const PictureEdges& edges)
	{
		return ((edges.Right - edges.Left) * (edges.Bottom - edges.Top));
	}

	// The largest box something lies on whose place is given in fractions of a 16:9 screen.
	static const Box* GetBox(const Vector2& pos, float minExtent = 0.0f)
	{
		for (const auto& box : Boxes)
		{
			const auto& edges = box.Edges;
			if (GetExtent(edges) <= minExtent)
				return nullptr;

			if (pos.x < (edges.Left - EDGE_TOLERANCE) || pos.x > (edges.Right + EDGE_TOLERANCE) ||
				pos.y < (edges.Top - EDGE_TOLERANCE) || pos.y > (edges.Bottom + EDGE_TOLERANCE))
			{
				continue;
			}

			// A box on a transparent picture is where that is seen.
			const auto* surface = (box.Kind == PictureKind::Sheet) ? g_Renderer.GetPictureSurface(box.ObjectID, box.SpriteID) : nullptr;
			auto surfacePos = Vector2((pos.x - edges.Left) / (edges.Right - edges.Left), (pos.y - edges.Top) / (edges.Bottom - edges.Top));
			if (surface == nullptr || surface->GetAlpha(surfacePos) >= SEEN_ALPHA)
				return &box;
		}

		return nullptr;
	}

	// The picture as a box, if it is one.
	static std::optional<Box> MakeBox(const DisplaySprite& displaySprite, float spriteAspect, const PictureEdges& reference, PictureKind kind)
	{
		auto size = Vector2(reference.Right - reference.Left, reference.Bottom - reference.Top);
		if (displaySprite.Orientation != 0 || (kind != PictureKind::Part && kind != PictureKind::Sheet) || !TestLarge(reference))
			return std::nullopt;

		auto screenSize = GetRealSize();
		auto edges = GetEdges(displaySprite, GetUnframedLayout(displaySprite, spriteAspect, kind));
		auto areaSize = Vector2(edges.Right - edges.Left, edges.Bottom - edges.Top) / size;

		// What keeps its share of the screen has another shape here.
		if (abs(((areaSize.x * screenSize.x) / (areaSize.y * screenSize.y)) - REFERENCE_ASPECT) > EDGE_TOLERANCE)
			return std::nullopt;

		auto start = Vector2(edges.Left, edges.Top) - (Vector2(reference.Left, reference.Top) * areaSize);
		return Box
		{
			reference,
			Vector4(start.x, start.y, start.x + areaSize.x, start.y + areaSize.y),
			displaySprite.ObjectID, displaySprite.SpriteID, kind
		};
	}

	static bool TestSamePlace(const Vector2& pos0, const Vector2& pos1)
	{
		constexpr auto TOLERANCE = 0.0001f;
		return (abs(pos0.x - pos1.x) < TOLERANCE && abs(pos0.y - pos1.y) < TOLERANCE);
	}

	static bool TestSameElement(const Element& element0, const Element& element1)
	{
		return (element0.IsText == element1.IsText && element0.ObjectID == element1.ObjectID && element0.SpriteID == element1.SpriteID &&
				TestSamePlace(element0.Position, element1.Position));
	}

	// The group a text or a picture is in, whose place is given in fractions of the screen.
	static const Group* GetGroup(const Element& element)
	{
		for (const auto& group : Groups)
		{
			for (const auto& groupElement : group.Elements)
			{
				if (TestSameElement(groupElement, element))
					return &group;
			}
		}

		return nullptr;
	}

	// How far two areas are from each other, less than 0 if one lies on the other.
	static float GetGap(const Vector4& edges0, const Vector4& edges1)
	{
		return std::max(
			std::max(edges0.x - edges1.z, edges1.x - edges0.z),
			std::max(edges0.y - edges1.w, edges1.y - edges0.w));
	}

	static bool TestNarrowScreen()
	{
		auto screenSize = GetRealSize();
		return (IsHandheld() && (screenSize.x / screenSize.y) < NARROW_ASPECT_MAX);
	}

	// Small pictures that are seen and lie on no box.
	static std::vector<Element> GetPictureElements()
	{
		auto size = GetSize();
		auto elements = std::vector<Element>{};
		for (const auto& displaySprite : DisplaySprites)
		{
			auto spriteAspect = g_Renderer.GetSpriteAspect(displaySprite.ObjectID, displaySprite.SpriteID);
			if (displaySprite.Source != DisplaySpritePhase::Control || !spriteAspect.has_value() || GetOpacity(displaySprite) <= 0.0f)
				continue;

			auto reference = GetEdges(displaySprite, GetReferenceLayout(displaySprite, *spriteAspect));
			auto referenceSize = Vector2(reference.Right - reference.Left, reference.Bottom - reference.Top);
			bool isBar = (reference.Left <= EDGE_TOLERANCE && reference.Right >= (1.0f - EDGE_TOLERANCE));
			if (isBar || referenceSize.x <= 0.0f || referenceSize.y <= 0.0f ||
				TestLarge(reference) || GetBox(reference.Anchor, GetExtent(reference)) != nullptr)
			{
				continue;
			}

			// What a script places at the corners of a picture follows them already.
			if (std::any_of(AnchorPositions.begin(), AnchorPositions.end(), [&](const Vector2& pos) { return TestSamePlace(pos, reference.Anchor); }))
				continue;

			auto edges = GetEdges(displaySprite, TestFrameNeed() ?
				GetUnframedLayout(displaySprite, *spriteAspect, PictureKind::Part) :
				GetPlainLayout(displaySprite, *spriteAspect));
			elements.push_back(Element
			{
				reference.Anchor, false, displaySprite.ObjectID, displaySprite.SpriteID,
				GetReferenceEdges(reference),
				Vector4(edges.Left, edges.Top, edges.Right, edges.Bottom) * Vector4(size.x, size.y, size.x, size.y)
			});
		}

		return elements;
	}

	// The texts scripts show now. They are drawn in the next frame, but the pictures beside them are already in this one.
	static std::vector<Element> GetTextElements()
	{
		TextElements.clear();

		IsMeasuring = true;
		g_GameStringsHandler->ProcessDisplayStrings(0.0f);
		IsMeasuring = false;

		return TextElements;
	}

	// Puts a group where it lies on a 16:9 screen: as far from the side it is at, and smaller only if it would not fit.
	static void PlaceGroup(Group& group)
	{
		auto extent = group.Elements.front().ReferenceEdges;
		for (const auto& element : group.Elements)
		{
			const auto& edges = element.ReferenceEdges;
			extent = Vector4(std::min(extent.x, edges.x), std::min(extent.y, edges.y), std::max(extent.z, edges.z), std::max(extent.w, edges.w));
		}

		// Side of the screen a group is at: 0 for left or top, 1 for right or bottom, or between them.
		auto getSide = [](float distance0, float distance1)
		{
			distance0 = std::max(distance0, 0.0f);
			distance1 = std::max(distance1, 0.0f);
			float side = ((distance0 + distance1) > EPSILON) ? (distance0 / (distance0 + distance1)) : 0.5f;
			return ((side < (1.0f / 3.0f)) ? 0.0f : ((side > (2.0f / 3.0f)) ? 1.0f : 0.5f));
		};

		auto size = GetSize();
		float sideX = getSide(extent.x, REFERENCE_SIZE.x - extent.z);
		float sideY = getSide(extent.y, REFERENCE_SIZE.y - extent.w);

		// The whole 16:9 screen always fits.
		float reach = (sideX == 0.0f) ? extent.z : ((sideX == 1.0f) ? (REFERENCE_SIZE.x - extent.x) :
			(std::max(abs(extent.x - (REFERENCE_SIZE.x / 2.0f)), abs(extent.z - (REFERENCE_SIZE.x / 2.0f))) * 2.0f));
		float scale = std::clamp((size.x - GROUP_MARGIN) / std::max(reach, 1.0f), size.x / REFERENCE_SIZE.x, 1.0f);

		auto areaSize = (REFERENCE_SIZE * scale) / size;
		auto start = Vector2((1.0f - areaSize.x) * sideX, (1.0f - areaSize.y) * sideY);
		group.Area = Vector4(start.x, start.y, start.x + areaSize.x, start.y + areaSize.y);

		for (auto& element : group.Elements)
		{
			element.Edges =
				(Vector4(start.x, start.y, start.x, start.y) * Vector4(size.x, size.y, size.x, size.y)) +
				(element.ReferenceEdges * scale);
		}
	}

	// Finds small pictures, and texts beside them, that would come closer to each other than on a 16:9 screen, or lie
	// on each other. They stay together with all that adjoins them. What moves goes its own way.
	static void UpdateGroups()
	{
		auto elements = (TestNarrowScreen() && FrameShare <= 0.0f) ? GetPictureElements() : std::vector<Element>{};
		AnchorPositions.clear();

		// On the way to a frame and back, all is moved from and to where it was.
		if (FrameShare > 0.0f)
			return;

		if (!elements.empty())
		{
			auto textElements = GetTextElements();
			elements.insert(elements.end(), textElements.begin(), textElements.end());
		}

		// The frame around a panel and the texts on it stay with the panel, which keeps its share of the screen.
		elements.erase(std::remove_if(elements.begin(), elements.end(), [](const Element& element)
		{
			return std::any_of(Panels.begin(), Panels.end(), [&](const Vector4& edges) { return (GetGap(element.ReferenceEdges, edges) < GROUP_MARGIN); });
		}), elements.end());

		auto screenSize = GetRealSize();
		bool isSameScreen = (screenSize == GroupScreenSize);
		bool isSame = (isSameScreen && std::equal(elements.begin(), elements.end(), PrevElements.begin(), PrevElements.end(), [](const Element& element0, const Element& element1)
		{
			return (TestSameElement(element0, element1) && element0.ReferenceEdges == element1.ReferenceEdges);
		}));
		if (isSame && AreGroupsFinal)
			return;

		auto prevGroups = std::exchange(Groups, {});
		auto prevElements = std::exchange(PrevElements, elements);
		GroupScreenSize = screenSize;
		AreGroupsFinal = true;

		// Those together in the last frame stay so, or the display would jump as a bar on it becomes shorter.
		// All others are groups of their own at first.
		auto groups = std::vector<Group>(isSameScreen ? prevGroups.size() : 0);
		int prevGroupCount = (int)groups.size();
		for (const auto& element : elements)
		{
			auto testSame = [&](const Element& prevElement)
			{
				return (prevElement.IsText == element.IsText && TestSamePlace(prevElement.Position, element.Position));
			};

			// What was not there before moves if something like it has left its place. Otherwise it has just appeared.
			auto testLeft = [&](const Element& prevElement)
			{
				return (prevElement.IsText == element.IsText && prevElement.ObjectID == element.ObjectID &&
						std::none_of(elements.begin(), elements.end(), [&](const Element& newElement)
						{
							return (newElement.IsText == prevElement.IsText && TestSamePlace(newElement.Position, prevElement.Position));
						}));
			};

			if (std::none_of(prevElements.begin(), prevElements.end(), testSame) &&
				std::any_of(prevElements.begin(), prevElements.end(), testLeft))
			{
				AreGroupsFinal = false;
				continue;
			}

			int index = 0;
			while (index < prevGroupCount && std::none_of(prevGroups[index].Elements.begin(), prevGroups[index].Elements.end(), testSame))
				index++;

			if (index == prevGroupCount)
			{
				groups.push_back(Group{ { element } });
			}
			else
			{
				groups[index].Elements.push_back(element);
			}
		}

		groups.erase(std::remove_if(groups.begin(), groups.end(), [](const Group& group) { return group.Elements.empty(); }), groups.end());

		auto testGrouped = [](const Group& group0, const Group& group1)
		{
			return (group0.Elements.size() > 1 || group1.Elements.size() > 1);
		};

		auto testPairs = [](const Group& group0, const Group& group1, const auto& func)
		{
			return std::any_of(group0.Elements.begin(), group0.Elements.end(), [&](const Element& element0)
			{
				return std::any_of(group1.Elements.begin(), group1.Elements.end(), [&](const Element& element1) { return func(element0, element1); });
			});
		};

		auto testClose = [&](const Group& group0, const Group& group1)
		{
			bool isGrouped = testGrouped(group0, group1);
			return testPairs(group0, group1, [&](const Element& element0, const Element& element1)
			{
				// Texts beside each other are fitted by themselves.
				if (element0.IsText && element1.IsText && !isGrouped)
					return false;

				// Of two that lie on each other, one is meant to.
				float referenceGap = GetGap(element0.ReferenceEdges, element1.ReferenceEdges);
				if (referenceGap < -GROUP_MARGIN)
					return false;

				return (GetGap(element0.Edges, element1.Edges) < (std::min(referenceGap, GROUP_MARGIN) - GROUP_TOLERANCE));
			});
		};

		auto testAdjoining = [&](const Group& group0, const Group& group1)
		{
			return (testGrouped(group0, group1) && testPairs(group0, group1, [](const Element& element0, const Element& element1)
			{
				return (GetGap(element0.ReferenceEdges, element1.ReferenceEdges) < GROUP_MARGIN);
			}));
		};

		// Joins the first two groups that pass a test, if there are any, and returns the joined group.
		auto joinGroups = [&](const auto& test) -> Group*
		{
			for (int i = 0; i < groups.size(); i++)
			{
				for (int j = i + 1; j < groups.size(); j++)
				{
					if (!test(groups[i], groups[j]))
						continue;

					groups[i].Elements.insert(groups[i].Elements.end(), groups[j].Elements.begin(), groups[j].Elements.end());
					groups.erase(groups.begin() + j);
					return &groups[i];
				}
			}

			return nullptr;
		};

		for (auto& group : groups)
		{
			if (group.Elements.size() > 1)
				PlaceGroup(group);
		}

		// What adjoins a group belongs to it, so that comes first. Ends, as there is one group less each time.
		Group* joinedGroup = nullptr;
		while ((joinedGroup = joinGroups(testAdjoining)) != nullptr || (joinedGroup = joinGroups(testClose)) != nullptr)
			PlaceGroup(*joinedGroup);

		for (const auto& group : groups)
		{
			if (group.Elements.size() > 1)
				Groups.push_back(group);
		}

		if (!Groups.empty() && prevGroups.empty())
			TENLog("Small pictures lie as on a 16:9 screen, to stay apart.", LogLevel::Info);
	}

	void UpdateFrame()
	{
		Boxes.clear();
		Panels.clear();

		auto cover = std::optional<DisplaySprite>{};
		bool isFrameNeeded = TestFrameNeed();
		if (isFrameNeeded || TestNarrowScreen())
		{
			for (const auto& displaySprite : DisplaySprites)
			{
				auto spriteAspect = g_Renderer.GetSpriteAspect(displaySprite.ObjectID, displaySprite.SpriteID);
				if (displaySprite.Source != DisplaySpritePhase::Control || !spriteAspect.has_value() || GetOpacity(displaySprite) <= 0.0f)
					continue;

				auto edges = GetEdges(displaySprite, GetReferenceLayout(displaySprite, *spriteAspect));
				auto kind = GetPictureKind(displaySprite, edges);

				// Without frames, a large picture is where the script has it, and so is what lies on it.
				if (!isFrameNeeded)
				{
					bool isSeenThrough = (kind == PictureKind::Overlay || (kind == PictureKind::Cover && GetOpacity(displaySprite) < HIDING_OPACITY));
					if (TestLarge(edges) && !isSeenThrough)
						Panels.push_back(GetReferenceEdges(edges));

					continue;
				}

				if (kind == PictureKind::Cover && (!cover.has_value() || GetOpacity(displaySprite) >= GetOpacity(*cover)))
					cover = displaySprite;

				auto box = MakeBox(displaySprite, *spriteAspect, edges, kind);
				if (box.has_value())
					Boxes.push_back(*box);

				if (kind == PictureKind::Part && displaySprite.ScaleMode == DisplaySpriteScaleMode::Stretch && TestLarge(edges))
					Panels.push_back(GetReferenceEdges(edges));
			}

			std::stable_sort(Boxes.begin(), Boxes.end(), [](const Box& box0, const Box& box1) { return (GetExtent(box0.Edges) > GetExtent(box1.Edges)); });

			// Boxes on a larger one lie there as well.
			for (auto& box : Boxes)
			{
				const auto* largerBox = GetBox(box.Edges.Anchor, GetExtent(box.Edges));
				if (largerBox != nullptr)
					box.Area = largerBox->Area;
			}
		}

		// One that comes at once does so in its frame. One that fades covers the screen like a tint, until it hides the game.
		auto testHiding = [](const std::optional<DisplaySprite>& picture) { return (picture.has_value() && GetOpacity(*picture) >= HIDING_OPACITY); };

		bool isHiding = testHiding(cover);
		float target = (isHiding ? 1.0f : 0.0f);
		if (cover.has_value() && Cover.has_value())
		{
			constexpr auto STEP = 1.0f / FRAME_TIME;
			FrameShare = std::clamp(target, FrameShare - STEP, FrameShare + STEP);
		}
		else
		{
			FrameShare = target;
		}

		if (isHiding && !testHiding(Cover))
			TENLog("A picture that hides the game is shown whole.", LogLevel::Info);

		Cover = cover;
		UpdateGroups();
	}

	DisplaySpriteLayoutData GetSpriteLayout(const DisplaySprite& displaySprite, float spriteAspect, float screenAspect)
	{
		auto layout = CalculateDisplaySpriteLayout(
			spriteAspect, displaySprite.Scale, displaySprite.Orientation, displaySprite.AlignMode, displaySprite.ScaleMode,
			screenAspect, screenAspect / DISPLAY_SPACE_ASPECT);

		bool isFrameNeeded = TestFrameNeed();
		if (displaySprite.Source != DisplaySpritePhase::Control || (!isFrameNeeded && Groups.empty()))
			return layout;

		auto referenceLayout = GetReferenceLayout(displaySprite, spriteAspect);
		auto framedLayout = GetAreaLayout(displaySprite.Position, referenceLayout, GetFrame());
		if (FrameShare >= 1.0f)
			return framedLayout;

		auto edges = GetEdges(displaySprite, referenceLayout);
		auto kind = GetPictureKind(displaySprite, edges);
		const auto* box = (kind == PictureKind::Part) ? GetBox(edges.Anchor, GetExtent(edges)) : nullptr;

		const auto* group = (kind == PictureKind::Part && box == nullptr) ?
			GetGroup(Element{ edges.Anchor, false, displaySprite.ObjectID, displaySprite.SpriteID }) :
			nullptr;

		if (box != nullptr || group != nullptr)
		{
			layout = GetAreaLayout(displaySprite.Position, referenceLayout, (box != nullptr) ? box->Area : group->Area);
		}
		else if (isFrameNeeded)
		{
			layout = GetUnframedLayout(displaySprite, spriteAspect, kind);
		}

		if (FrameShare <= 0.0f)
			return layout;

		// On the way to the frame. The edges of an upright picture move as evenly as those of the frame.
		if (displaySprite.Orientation == 0)
		{
			for (auto* end : { &layout, &framedLayout })
			{
				end->HalfSize *= end->AspectCorrection;
				end->AspectCorrection = Vector2::One;
			}
		}

		layout.HalfSize = Vector2::Lerp(layout.HalfSize, framedLayout.HalfSize, FrameShare);
		layout.AspectCorrection = Vector2::Lerp(layout.AspectCorrection, framedLayout.AspectCorrection, FrameShare);
		layout.Offset = Vector2::Lerp(layout.Offset, framedLayout.Offset, FrameShare);
		return layout;
	}

	DisplaySpriteLayoutData GetAnchorLayout(const DisplaySprite& displaySprite, float spriteAspect, float screenAspect)
	{
		bool isFrameNeeded = TestFrameNeed();
		if (isFrameNeeded || TestNarrowScreen())
			AnchorPositions.push_back(displaySprite.Position / DISPLAY_SPACE_RES);

		if (isFrameNeeded)
		{
			auto referenceLayout = GetReferenceLayout(displaySprite, spriteAspect);
			auto edges = GetEdges(displaySprite, referenceLayout);
			if (FrameShare > 0.0f || GetBox(edges.Anchor, GetExtent(edges)) != nullptr ||
				MakeBox(displaySprite, spriteAspect, edges, GetPictureKind(displaySprite, edges)).has_value())
			{
				return referenceLayout;
			}
		}

		return GetSpriteLayout(displaySprite, spriteAspect, screenAspect);
	}

	std::vector<Vector4> GetFrameSides()
	{
		if (FrameShare <= 0.0f)
			return {};

		auto area = GetArea();
		auto start = Vector2(area.x, area.y) * DISPLAY_SPACE_RES;
		auto end = Vector2(area.z, area.w) * DISPLAY_SPACE_RES;

		auto sides = std::vector<Vector4>{};
		if (start.x > 0.0f)
			sides.push_back(Vector4(0.0f, 0.0f, start.x, DISPLAY_SPACE_RES.y));
		if (end.x < DISPLAY_SPACE_RES.x)
			sides.push_back(Vector4(end.x, 0.0f, DISPLAY_SPACE_RES.x, DISPLAY_SPACE_RES.y));
		if (start.y > 0.0f)
			sides.push_back(Vector4(start.x, 0.0f, end.x, start.y));
		if (end.y < DISPLAY_SPACE_RES.y)
			sides.push_back(Vector4(start.x, end.y, end.x, DISPLAY_SPACE_RES.y));

		return sides;
	}

	float GetFrameAlpha()
	{
		return (Cover.has_value() ? GetOpacity(*Cover) : 0.0f);
	}

	// Over all pictures, so that none reaches out of the frame. One behind the items a script shows leaves them free.
	int GetFramePriority()
	{
		return ((Cover.has_value() && Cover->Priority < 0) ? -1 : INT_MAX);
	}

	static void MeasureText(Text& text)
	{
		text.Lines = g_Renderer.GetStringLineRects(text.String, text.Position, text.Area, text.Scale, text.Flags);
	}

	static Vector4 GetTextBox(const Text& text)
	{
		auto box = text.Lines.front();
		for (const auto& line : text.Lines)
			box = Vector4(std::min(box.x, line.x), std::min(box.y, line.y), std::max(box.z, line.z), std::max(box.w, line.w));

		return box;
	}

	static bool TestBoxes(const Vector4& box0, const Vector4& box1)
	{
		return (box0.x < box1.z && box0.z > box1.x && box0.y < box1.w && box0.w > box1.y);
	}

	// Where the text lies on the reference screen, in its pixels.
	static Vector4 GetReferenceTextBox(const Text& text)
	{
		auto screenSize = GetRealSize();
		auto pos = text.Position / DISPLAY_SPACE_RES;
		auto box = GetTextBox(text);
		float letterScale = GetLetterScale(REFERENCE_SIZE) / GetLetterScale(screenSize);
		return Vector4(
			(pos.x * REFERENCE_SIZE.x) + ((box.x - (pos.x * screenSize.x)) * letterScale),
			(pos.y * REFERENCE_SIZE.y) + ((box.y - (pos.y * screenSize.y)) * letterScale),
			(pos.x * REFERENCE_SIZE.x) + ((box.z - (pos.x * screenSize.x)) * letterScale),
			(pos.y * REFERENCE_SIZE.y) + ((box.w - (pos.y * screenSize.y)) * letterScale));
	}

	// Whether a text stands right below another at the same place, as the words of someone do below their name.
	static bool TestLinedUp(const Text& text0, const Text& text1)
	{
		constexpr auto ALIGN_FLAGS = (int)PrintStringFlags::Center | (int)PrintStringFlags::Right;

		if (abs(text0.Position.x - text1.Position.x) > (DISPLAY_SPACE_RES.x * EDGE_TOLERANCE) || ((text0.Flags ^ text1.Flags) & ALIGN_FLAGS))
			return false;

		// On the reference screen they are as far apart as the script means them to be.
		auto box0 = GetReferenceTextBox(text0);
		auto box1 = GetReferenceTextBox(text1);
		float lineHeight = std::max((box0.w - box0.y) / text0.Lines.size(), (box1.w - box1.y) / text1.Lines.size());
		return (box1.y < (box0.w + lineHeight) && box0.y < (box1.w + lineHeight));
	}

	// How much smaller two texts beside each other must become to stay apart as on the reference screen, or at
	// least by a margin: a word and the number after it have places of their own.
	static float GetNeighborRatio(const Text& text0, const Text& text1, float margin)
	{
		auto reference0 = GetReferenceTextBox(text0);
		auto reference1 = GetReferenceTextBox(text1);
		if (reference0.y >= reference1.w || reference1.y >= reference0.w)
			return 1.0f;

		if (reference0.x > reference1.x)
			return GetNeighborRatio(text1, text0, margin);

		float referenceGap = reference1.x - reference0.z;
		if (referenceGap < 0.0f)
			return 1.0f;

		// The places stay, the letters shrink towards them.
		auto screenSize = GetRealSize();
		float distance = ((text1.Position.x - text0.Position.x) / DISPLAY_SPACE_RES.x) * screenSize.x;
		float gap = referenceGap * (GetLetterScale(screenSize) / GetLetterScale(REFERENCE_SIZE));
		float width = distance - (GetTextBox(text1).x - GetTextBox(text0).z);
		if (width <= 0.0f || distance <= 0.0f)
			return 1.0f;

		return std::min(1.0f, std::max(distance / (width + gap), (distance - margin) / width));
	}

	// Makes a text smaller that reaches over the side of the area, if it had room on the reference screen, or
	// over one beside it. Texts lined up with it become as much smaller, so that they stay so.
	static void FitTexts()
	{
		auto screenSize = GetRealSize();
		auto area = GetArea();

		float areaLeft = area.x * screenSize.x;
		float areaRight = area.z * screenSize.x;
		float areaWidth = areaRight - areaLeft;
		float margin = areaWidth * TEXT_MARGIN;
		float widthMax = (areaWidth * (REFERENCE_SIZE.x / GetSize().x)) * (1.0f + (TEXT_MARGIN * 2));

		auto openTexts = std::vector<Text*>{};
		for (auto& text : Texts)
		{
			if (text.IsOnBox || text.Lines.empty())
				continue;

			auto box = GetTextBox(text);
			if ((std::max(box.z + margin, areaRight) - std::min(box.x - margin, areaLeft)) <= widthMax)
				openTexts.push_back(&text);
		}

		while (!openTexts.empty())
		{
			auto group = std::vector<Text*>{ openTexts.back() };
			openTexts.pop_back();
			for (int i = 0; i < group.size(); i++)
			{
				auto it = std::stable_partition(openTexts.begin(), openTexts.end(), [&](const Text* text)
				{
					return (!TestLinedUp(*group[i], *text) && GetNeighborRatio(*group[i], *text, margin) >= 1.0f);
				});
				group.insert(group.end(), it, openTexts.end());
				openTexts.erase(it, openTexts.end());
			}

			float left = areaLeft;
			float right = areaRight;
			for (const auto* text : group)
			{
				auto box = GetTextBox(*text);
				left = std::min(left, box.x - margin);
				right = std::max(right, box.z + margin);
			}

			float letterRatio = 1.0f;
			for (int i = 0; i < group.size(); i++)
			{
				for (int j = i + 1; j < group.size(); j++)
					letterRatio = std::min(letterRatio, GetNeighborRatio(*group[i], *group[j], margin));
			}

			float ratio = areaWidth / (right - left);
			if (ratio >= 1.0f && letterRatio >= 1.0f)
				continue;

			for (auto* text : group)
			{
				text->Position.x = (area.x * DISPLAY_SPACE_RES.x) + ((text->Position.x - ((left / screenSize.x) * DISPLAY_SPACE_RES.x)) * ratio);
				text->Area *= ratio * letterRatio;
				text->Scale *= ratio * letterRatio;
				MeasureText(*text);
			}
		}
	}

	// Moves texts out from under the touch buttons at the top. What they would then cover moves on as well.
	static void ClearButtons(const Vector4& buttons)
	{
		auto sortedTexts = std::vector<Text*>{};
		for (auto& text : Texts)
		{
			if (!text.Lines.empty())
				sortedTexts.push_back(&text);
		}

		std::stable_sort(
			sortedTexts.begin(), sortedTexts.end(),
			[](const Text* text0, const Text* text1)
			{
				return (text0->Lines.front().y < text1->Lines.front().y);
			});

		auto screenSize = GetRealSize();
		auto movedBoxes = std::vector<std::pair<Vector4, Vector4>>{}; // Before and after.
		for (auto* text : sortedTexts)
		{
			auto box = GetTextBox(*text);
			float top = box.y;

			for (const auto& line : text->Lines)
			{
				if (TestBoxes(line, buttons))
					top = buttons.w;
			}

			for (const auto& [prevBox, movedBox] : movedBoxes)
			{
				if (!TestBoxes(box, prevBox) && TestBoxes(Vector4(box.x, top, box.z, top + (box.w - box.y)), movedBox))
					top = movedBox.w;
			}

			float offset = top - box.y;
			if (offset <= 0.0f || (box.w + offset) > screenSize.y)
				continue;

			text->Position.y += (offset / screenSize.y) * DISPLAY_SPACE_RES.y;
			movedBoxes.push_back({ box, Vector4(box.x, box.y + offset, box.z, box.w + offset) });
		}
	}

	void AddText(const std::string& string, const Vector2& pos, const Vector2& area, const Color& color, float scale, int flags)
	{
		auto size = GetSize();
		auto text = Text{ string, (pos / size) * DISPLAY_SPACE_RES, (area / size) * DISPLAY_SPACE_RES, color, scale, flags };

		const auto* box = GetBox(pos / size);
		const auto* group = (const Group*)nullptr;
		if (box == nullptr && TestNarrowScreen())
		{
			auto element = Element{ pos / size, true };
			group = GetGroup(element);

			if (IsMeasuring && color.w > 0.0f)
				MeasureText(text);

			if (!text.Lines.empty())
			{
				float pixelScale = GetLetterScale(REFERENCE_SIZE) / GetLetterScale(GetRealSize());
				element.ReferenceEdges = GetReferenceTextBox(text);
				element.Edges = GetTextBox(text) * pixelScale;
				TextElements.push_back(element);
			}
		}

		if (IsMeasuring)
			return;

		if (box != nullptr || group != nullptr || FrameShare > 0.0f)
		{
			auto unframedArea = (box != nullptr) ? box->Area : ((group != nullptr) ? group->Area : WHOLE_SCREEN);
			auto screenArea = GetArea(unframedArea);
			auto screenSize = GetRealSize();
			float letterScale = GetAreaLetterScale(unframedArea);

			text.Position = (Vector2(screenArea.x, screenArea.y) + ((pos / size) * GetSize(screenArea))) * DISPLAY_SPACE_RES;
			text.Area = ((area * (letterScale / GetLetterScale(REFERENCE_SIZE))) / screenSize) * DISPLAY_SPACE_RES;
			text.Scale *= letterScale / GetLetterScale(screenSize);
			text.IsOnBox = (box != nullptr || group != nullptr);
		}

		Texts.push_back(text);
	}

	void DrawTexts()
	{
		auto screenSize = GetRealSize();
		bool canFit = ((screenSize.x / screenSize.y) < (REFERENCE_ASPECT - EDGE_TOLERANCE) && FrameShare < 1.0f);

		auto buttons = GetTouchTopArea();
		if (canFit || buttons.has_value())
		{
			for (auto& text : Texts)
				MeasureText(text);

			if (canFit)
				FitTexts();
		}

		if (buttons.has_value())
			ClearButtons(*buttons);

		for (const auto& text : Texts)
			g_Renderer.AddString(text.String, text.Position, text.Area, text.TextColor, text.Scale, text.Flags);

		Texts.clear();
	}
}

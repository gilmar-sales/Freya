#include <Freya/Core/UiContext.hpp>
#include <Freya/Math/Math.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

namespace
{
    using Kind = fra::UiEventType;
    struct UiEvents : testing::Test
    {
        fra::EventManager                    manager;
        fra::UiDraw                          draw;
        fra::UiContext                       ui { &draw };
        std::vector<fra::UiInteractionEvent> received;
        void                                 SetUp() override
        {
            ui.BindEvents(manager);
            manager.Subscribe<fra::UiInteractionEvent>([this](const auto& e) {
                received.push_back(e);
            });
        }
        void TearDown() override { ui.UnbindEvents(manager); }
        void begin() { ui.Begin(.016f, { 1920, 1080 }); }
        int  count(Kind k) const
        {
            return std::ranges::count(
                received, k, &fra::UiInteractionEvent::type);
        }
        void press()
        {
            manager.Send(fra::MouseButtonPressedEvent {
                .button = fra::MouseButton::Left });
        }
        void release()
        {
            manager.Send(fra::MouseButtonReleasedEvent {
                .button = fra::MouseButton::Left });
        }
    };
} // namespace

TEST_F(UiEvents, OwnedMetadataAndEdgesAreDeliveredAtEnd)
{
    ui.SetPointerFramebuffer(20, 10);
    press();
    release();
    begin();
    ui.SetNextEventTag(std::string("menu.confirm"));
    ui.SetNextVariant("primary");
    EXPECT_TRUE(ui.Button(std::string("Accept")));
    EXPECT_TRUE(received.empty());
    ui.End();
    ASSERT_EQ(count(Kind::Clicked), 1);
    EXPECT_EQ(received.back().label, "Accept");
    EXPECT_EQ(received.back().tag, "menu.confirm");
    EXPECT_EQ(received.back().variant, "primary");
    EXPECT_EQ(count(Kind::Pressed), 1);
    EXPECT_EQ(count(Kind::Released), 1);
    begin();
    ui.Button("Accept");
    ui.End();
    EXPECT_EQ(count(Kind::HoverEnter), 1);
    begin();
    ui.End();
    EXPECT_EQ(count(Kind::HoverLeave), 1);
}

TEST_F(UiEvents, DisabledAndSuppressedRowsStaySilent)
{
    bool on = false;
    for (int i = 0; i < 3; ++i)
    {
        ui.SetPointerFramebuffer(10, 10);
        press();
        release();
        begin();
        if (i == 0)
            ui.BeginDisabled(true);
        if (i == 1)
            ui.SuppressNextEvents();
        if (i == 2)
            ui.SetEventsEnabled(false);
        EXPECT_EQ(ui.Checkbox("Music", &on), i != 0);
        if (i == 0)
            ui.EndDisabled();
        ui.End();
        EXPECT_TRUE(received.empty());
    }
}

TEST_F(UiEvents, RebindingDoesNotLeaveKeyboardListenersBehind)
{
    fra::EventManager other;
    ui.BindEvents(other);
    bool value = false;
    begin();
    ui.FocusNextItem();
    ui.Checkbox("Mute", &value);
    ui.End();
    manager.Send(fra::KeyPressedEvent { .key = fra::KeyCode::Return });
    begin();
    EXPECT_FALSE(ui.Checkbox("Mute", &value));
    ui.End();
    EXPECT_TRUE(received.empty());
    ui.UnbindEvents(other);
}

TEST_F(UiEvents, GamepadActivationPublishesValuesOnlyOnce)
{
    bool value = false;
    begin();
    ui.FocusNextItem();
    ui.Checkbox("Voice", &value);
    ui.End();
    manager.Send(fra::GamepadButtonPressedEvent {
        .button = fra::GamepadButton::GamepadButtonSouth });
    begin();
    EXPECT_TRUE(ui.Checkbox("Voice", &value));
    ui.End();
    ASSERT_EQ(count(Kind::ValueChanged), 1);
    EXPECT_EQ(received.back().previousValue, 0);
    EXPECT_EQ(received.back().currentValue, 1);
    begin();
    EXPECT_FALSE(ui.Checkbox("Voice", &value));
    ui.End();
    EXPECT_EQ(count(Kind::FocusGained), 1);
    EXPECT_EQ(count(Kind::ValueChanged), 1);
}

TEST_F(UiEvents, DragAndDropReportTheSourceAndDestination)
{
    ui.SetPointerFramebuffer(8, 8);
    press();
    begin();
    ui.ItemSlot("source", {}, 0, false);
    ASSERT_TRUE(ui.BeginDragDropSource("item", 42));
    ui.End();
    release();
    ui.SetPointerFramebuffer(20, 90);
    begin();
    ui.ItemSlot("source", {}, 0, false);
    ui.ItemSlot("target", {}, 0, false);
    std::uint64_t payload = 0;
    EXPECT_TRUE(ui.AcceptDragDropPayload("item", &payload));
    ui.End();
    EXPECT_EQ(payload, 42);
    EXPECT_EQ(count(Kind::DragStarted), 1);
    EXPECT_EQ(count(Kind::Dropped), 1);
    EXPECT_EQ(count(Kind::DragEnded), 1);
}

TEST_F(UiEvents, AnimationMarkerFiresOnForwardCrossingOnly)
{
    int calls = 0;
    manager.Subscribe<fra::UiAnimationEvent>([&](const auto& e) {
        ++calls;
        EXPECT_EQ(e.marker, "unlock");
    });
    begin();
    ui.AnimationMarker("chest", "unlock", .4f, 0, .4f);
    ui.AnimationMarker("chest", "unlock", .4f, .4f, .8f);
    ui.AnimationMarker("chest", "unlock", .4f, .8f, .1f);
    ui.End();
    EXPECT_EQ(calls, 1);
}

TEST_F(UiEvents, ResponsiveGridAndRadialChoice)
{
    begin();
    ui.PushParent({ 0, 0, 320, 200 });
    EXPECT_EQ(ui.BeginResponsiveGrid("responsive", 100, 40, 10), 3);
    ui.Button("A");
    EXPECT_EQ(ui.LastItemRect().w, 100);
    ui.EndGrid();
    ui.PopParent();
    ui.End();
    ui.SetPointerFramebuffer(200, 100);
    press();
    begin();
    const std::string_view names[] = { "Heal", "Attack" };
    EXPECT_EQ(ui.RadialMenu(names, { 200, 200 }, 100), 0);
    ui.End();
    EXPECT_EQ(count(Kind::Selected), 1);
}

TEST(UiFeatures, ProjectionAndReversibleTransition)
{
    fra::UiRect view { 10, 30, 200, 80 };
    fra::Mat4   vp { 1 };
    EXPECT_EQ(fra::ProjectUiPoint({ 0, 0, .5f }, vp, view), fra::Vec2(110, 70));
    EXPECT_FALSE(fra::ProjectUiPoint({ 0, 0, -1 }, vp, view));
    EXPECT_FALSE(fra::ProjectUiPoint({ 2, 0, 1 }, vp, view));
    fra::UiTransition t { 0, 1 };
    EXPECT_FLOAT_EQ(t.Advance(.5f, true), .5f);
    EXPECT_LT(t.Advance(.1f, false), .5f);
    EXPECT_EQ(t.Advance(0, true, true), 1);
}

TEST(UiFeatures, LayerVisibilityOrderingAndInlineIcon)
{
    fra::UiDraw        draw;
    const fra::UiLayer layers[] = {
        {},
        { .visible = false },
        { .material = { .effect = fra::UiEffect::Custom, .customId = 3 },
          .inset    = { 2, 4, 6, 8 } }
    };
    draw.Layers({ 0, 0, 100, 60 }, layers);
    const fra::UiTextRun text[] = { { .size = 18,
                                      .icon = fra::TextureHandle { 7, 1 } } };
    EXPECT_EQ(draw.RichText({ 0, 0, 120, 40 }, text), 18);
    std::vector<fra::UiQuad> out;
    draw.Snapshot(out);
    ASSERT_EQ(out.size(), 3u);
    EXPECT_EQ(out[1].rect, fra::Vec4(2, 4, 92, 48));
    EXPECT_EQ(out[1].materialParams.y, 19);
    EXPECT_EQ(out[2].textureIndex, 9u);
}

#include <gtest/gtest.h>

#include "Freya/Platform/Clipboard.hpp"
#include "Freya/Platform/FileDialog.hpp"
#include "Freya/Platform/Paths.hpp"
#include "Freya/Platform/Platform.hpp"

// None of these tests initialize a video subsystem.

TEST(Platform, ClipboardIsUnavailableWithoutVideo)
{
    EXPECT_FALSE(fra::Clipboard::GetText().has_value());
    EXPECT_FALSE(fra::Clipboard::SetText("freya"));
    EXPECT_FALSE(fra::Clipboard::HasText());
}

TEST(Platform, HomeFolderIsAbsolute)
{
    EXPECT_TRUE(
        fra::Paths::UserFolder(fra::UserFolderKind::Home).is_absolute());
}

TEST(Platform, MouseStateTestsButtonBits)
{
    fra::MouseState state;
    state.buttons = 1u << 2; // right
    EXPECT_TRUE(state.IsDown(fra::MouseButton::Right));
    EXPECT_FALSE(state.IsDown(fra::MouseButton::Left));
}

TEST(Platform, IdleFileDialogIgnoresPoll)
{
    fra::FileDialog dialog;
    EXPECT_FALSE(dialog.Busy());
    dialog.Poll();
    EXPECT_FALSE(dialog.Busy());
}

TEST(Platform, ReportsItsVersion)
{
    EXPECT_EQ(fra::Platform::Version().rfind("SDL 3.", 0), 0u);
}

#pragma once
// Do not apply asynchronous world changes in unpaused menus or transitional cells.
namespace TS {
    inline bool WorldFrameSafe() {
        auto* p=RE::PlayerCharacter::GetSingleton();
        auto* ui=RE::UI::GetSingleton();
        if (!p || !p->Is3DLoaded() || p->IsDead() || !p->GetParentCell() ||
            !ui || ui->GameIsPaused()) return false;
        for (const char* name : {"Loading Menu", "Main Menu", "Fader Menu",
            "MapMenu", "Journal Menu", "Dialogue Menu", "ContainerMenu", "InventoryMenu",
            "BarterMenu", "Crafting Menu", "MagicMenu", "Console", "Sleep/Wait Menu",
            "TweenMenu", "Book Menu", "Lockpicking Menu", "GiftMenu", "RaceSex Menu"})
            if (ui->IsMenuOpen(name)) return false;
        return true;
    }
}

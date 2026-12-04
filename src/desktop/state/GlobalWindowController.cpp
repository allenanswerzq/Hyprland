#include "GlobalWindowController.hpp"

#include "WindowState.hpp"
#include "../view/window/Window.hpp"
#include "../view/window/WindowGroupMembership.hpp"
#include "../view/window/WindowPresentation.hpp"
#include "../view/Group.hpp"
#include "../../output/Monitor.hpp"
#include "../../layout/LayoutManager.hpp"
#include "../../layout/target/Target.hpp"
#include "../../managers/fullscreen/FullscreenController.hpp"
#include "../../managers/screenshare/ScreenshareManager.hpp"
#include "../../actors/Actors.hpp"
#include "../../embed/WindowEmbeds.hpp"
#include "../../debug/log/Logger.hpp"

using namespace Desktop;

UP<CGlobalWindowController>& Desktop::globalWindowController() {
    static UP<CGlobalWindowController> p = makeUnique<CGlobalWindowController>();
    return p;
}

void CGlobalWindowController::updateAllWindowsDecorations() const {
    for (auto const& w : Desktop::windowState()->windows()) {
        if (!w->mapped())
            continue;

        w->presentation().refreshValues();
    }
}

void CGlobalWindowController::updateSuspendedStates() const {
    if (!Desktop::windowState())
        return;

    for (auto const& w : Desktop::windowState()->windows()) {
        updateSuspendedState(w);
    }
}

static bool shownOnItsWorkspace(const PHLWINDOW& window) {
    return !window->isHidden() && window->m_workspace &&
        (window->m_workspace->visible() || (Screenshare::mgr() && Screenshare::mgr()->isBorrowedWorkspaceCaptured(window->m_workspace)));
}

void CGlobalWindowController::updateSuspendedState(const PHLWINDOW& window) const {
    if (!window || !window->mapped())
        return;

    // A window embedded in another one (src/embed) is seen on its own workspace, and also
    // wherever its host is seen.
    const auto HOST = Embed::hostOf(window);
    window->setSuspended(!shownOnItsWorkspace(window) && !(HOST && shownOnItsWorkspace(HOST)));
}

void CGlobalWindowController::moveWindowToWorkspace(PHLWINDOW pWindow, PHLWORKSPACE pWorkspace) const {
    if (!pWindow || !pWorkspace)
        return;

    if ((pWindow->m_state & Desktop::View::WINDOW_STATE_PINNED) && pWorkspace->type() == Workspace::eWorkspaceType::SPECIAL)
        return;

    if (pWindow->m_workspace == pWorkspace)
        return;

    // A window lives only on workspaces of the actor that controls it.
    if (Actors::actorOf(pWorkspace) != Actors::controllerOf(pWindow)) {
        LOG(Log::DEBUG, "Refusing to move {} to workspace {}: it belongs to another actor", pWindow, pWorkspace->addressableName());
        return;
    }

    const auto OLD_WORKSPACE  = pWindow->m_workspace;
    const bool FULLSCREEN     = Fullscreen::controller()->isFullscreen(pWindow);
    const auto FULLSCREENMODE = Fullscreen::controller()->getFullscreenModes(pWindow).internal;
    const auto LAYOUT_AWARE   = FULLSCREEN ? Fullscreen::controller()->layoutManagedFS(pWindow) : false;

    if (FULLSCREEN)
        Fullscreen::controller()->setFullscreenMode(pWindow, Fullscreen::FSMODE_NONE);

    const PHLWINDOW pFirstWindowOnWorkspace   = pWorkspace->getFirstWindow();
    const int       visibleWindowsOnWorkspace = pWorkspace->getWindowCount(true, std::nullopt, true);
    const auto      POSTOMON                  = pWindow->position(Desktop::View::IGeometric::GEOMETRIC_GOAL) - (pWindow->m_monitor ? pWindow->m_monitor->m_position : Vector2D{});
    const auto      PWORKSPACEMONITOR         = pWorkspace->m_monitor.lock();

    pWindow->moveToWorkspace(pWorkspace);
    pWindow->m_monitor = pWorkspace->m_monitor;

    static auto PGROUPONMOVETOWORKSPACE = CConfigValue<Config::INTEGER>("group:group_on_movetoworkspace");
    if (*PGROUPONMOVETOWORKSPACE && visibleWindowsOnWorkspace == 1 && pFirstWindowOnWorkspace && pFirstWindowOnWorkspace != pWindow &&
        pFirstWindowOnWorkspace->grouping().group() && pWindow->grouping().canBeGroupedInto(pFirstWindowOnWorkspace->grouping().group())) {
        pFirstWindowOnWorkspace->grouping().group()->add(pWindow);
    } else {
        if (pWindow->isFloating())
            pWindow->layoutTarget()->setPositionGlobal(CBox{POSTOMON + PWORKSPACEMONITOR->m_position, pWindow->layoutTarget()->position().size()});
    }

    pWindow->updateToplevel();
    pWindow->m_ruleApplicator->propertiesChanged(Desktop::Rule::RULE_PROP_ON_WORKSPACE);
    pWindow->presentation().uncacheDecorations();

    if (pWindow->grouping().group())
        pWindow->grouping().group()->updateWorkspace(pWorkspace);

    g_layoutManager->newTarget(pWindow->layoutTarget(), pWorkspace->space());

    if (FULLSCREEN)
        Fullscreen::controller()->setFullscreenMode(pWindow, FULLSCREENMODE, std::nullopt, LAYOUT_AWARE);

    pWorkspace->updateWindows();
    if (pWindow->m_workspace)
        pWindow->m_workspace->updateWindows();
    updateSuspendedStates();

    if (Screenshare::mgr()) {
        if (OLD_WORKSPACE && !OLD_WORKSPACE->visible())
            Screenshare::mgr()->onBorrowedWorkspaceChanged(OLD_WORKSPACE);
        if (!pWorkspace->visible())
            Screenshare::mgr()->onBorrowedWorkspaceChanged(pWorkspace);
    }
}

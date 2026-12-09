#include "ScreenshareManager.hpp"
#include "../../actors/Actors.hpp"
#include "../../render/Renderer.hpp"
#include "../../Compositor.hpp"
#include "../../desktop/state/GlobalWindowController.hpp"
#include "../../desktop/view/window/Window.hpp"
#include "../../desktop/view/window/WindowPresentation.hpp"
#include "../../output/Monitor.hpp"
#include "../../protocols/core/Seat.hpp"
#include "../../state/MonitorState.hpp"
#include "../../workspace/HLWorkspace.hpp"
#include "WorkspaceCaptureSource.hpp"
#include "../permissions/DynamicPermissionManager.hpp"
#include "hyprland-workspace-image-capture-source-v1.hpp"

using namespace Screenshare;

CScreenshareManager::CScreenshareManager() {
    ;
}

void CScreenshareManager::onOutputCommit(PHLMONITOR monitor, bool copyFBPrepared) {
    std::erase_if(m_sessions, [&](const WP<CScreenshareSession>& session) { return session.expired(); });

    const auto matchesBorrowedVisibleMonitor = [&](const CScreenshareSession& session) {
        if (!session.isBorrowedAgentDesktop())
            return false;
        const auto SESSION_MON = session.monitor();
        const auto BORROW_WS   = SESSION_MON ? Actors::borrowWorkspace(SESSION_MON->m_actor) : nullptr;
        return BORROW_WS && BORROW_WS->visible() && BORROW_WS->m_monitor.lock() == monitor;
    };

    for (const auto& session : m_sessions) {
        if (!session || !session->m_sharing || !matchesBorrowedVisibleMonitor(*session))
            continue;

        const bool HAS_PENDING = std::ranges::any_of(m_pendingFrames, [&](const auto& frame) { return frame && frame->m_shared && !frame->done() && frame->m_session == session; });
        if (!HAS_PENDING)
            session->m_borrowedDirty = true;
    }

    // if no pending frames, and no sessions are sharing, then unblock ds
    if (m_pendingFrames.empty()) {
        for (const auto& session : m_sessions) {
            if (!session->m_stopped && session->m_sharing)
                return;
        }

        return; // nothing to share
    }

    std::ranges::for_each(m_pendingFrames, [&](WP<CScreenshareFrame>& frame) {
        if (frame.expired() || !frame->m_shared || frame->done())
            return;

        if (frame->m_session->isBorrowedAgentDesktop()) {
            if (frame->m_session->monitor() != monitor && !matchesBorrowedVisibleMonitor(*frame->m_session))
                return;
        } else {
            if (frame->m_session->monitor() != monitor)
                return;

            if (!copyFBPrepared && (frame->m_session->m_type == SHARE_MONITOR || frame->m_session->m_type == SHARE_REGION))
                return;
        }

        if (frame->m_session->m_type == SHARE_WINDOW) {
            CBox geometry = frame->m_session->m_window->geometricBox(Desktop::View::IGeometric::GEOMETRIC_CURRENT);
            if (geometry.intersection({monitor->m_position, monitor->m_size}).empty())
                return;
        }

        frame->copy();
    });

    std::erase_if(m_pendingFrames, [&](const WP<CScreenshareFrame>& frame) { return frame.expired() || frame->done(); });
}

UP<CScreenshareSession> CScreenshareManager::newSession(wl_client* client, PHLMONITOR monitor) {
    if UNLIKELY (!monitor || !State::monitorState()->contains(monitor)) {
        LOG(Log::ERR, "Client requested sharing of a monitor that is gone");
        return nullptr;
    }

    UP<CScreenshareSession> session = UP<CScreenshareSession>(new CScreenshareSession(monitor, client));

    session->m_self = session;
    m_sessions.emplace_back(session);

    return session;
}

UP<CScreenshareSession> CScreenshareManager::newSession(wl_client* client, PHLMONITOR monitor, CBox captureRegion) {
    if UNLIKELY (!monitor || !State::monitorState()->contains(monitor)) {
        LOG(Log::ERR, "Client requested sharing of a monitor that is gone");
        return nullptr;
    }

    UP<CScreenshareSession> session = UP<CScreenshareSession>(new CScreenshareSession(monitor, captureRegion, client));

    session->m_self = session;
    m_sessions.emplace_back(session);

    return session;
}

UP<CScreenshareSession> CScreenshareManager::newSession(wl_client* client, PHLWINDOW window) {
    if UNLIKELY (!window || !window->mapped()) {
        LOG(Log::ERR, "Client requested sharing of window that is gone or not shareable!");
        return nullptr;
    }

    UP<CScreenshareSession> session = UP<CScreenshareSession>(new CScreenshareSession(window, client));

    session->m_self = session;
    m_sessions.emplace_back(session);

    return session;
}

UP<CScreenshareSession> CScreenshareManager::newSession(wl_client* client, SP<CWorkspaceCaptureSource> workspace) {
    if UNLIKELY (!workspace) {
        LOG(Log::ERR, "Client requested sharing of workspace that is gone or not shareable!");
        return nullptr;
    }

    UP<CScreenshareSession> session = UP<CScreenshareSession>(new CScreenshareSession(workspace, client));

    session->m_self = session;
    m_sessions.emplace_back(session);

    return session;
}

UP<CCursorshareSession> CScreenshareManager::newCursorSession(wl_client* client, WP<CWLPointerResource> pointer) {
    UP<CCursorshareSession> session = UP<CCursorshareSession>(new CCursorshareSession(client, pointer));

    session->m_self = session;
    m_cursorSessions.emplace_back(session);

    return session;
}

WP<CScreenshareSession> CScreenshareManager::getManagedSession(wl_client* client, PHLMONITOR monitor) {
    return getManagedSession(SHARE_MONITOR, client, monitor, nullptr, nullptr, {});
}

WP<CScreenshareSession> CScreenshareManager::getManagedSession(wl_client* client, PHLMONITOR monitor, CBox captureBox) {

    return getManagedSession(SHARE_REGION, client, monitor, nullptr, nullptr, captureBox);
}

WP<CScreenshareSession> CScreenshareManager::getManagedSession(wl_client* client, PHLWINDOW window) {
    return getManagedSession(SHARE_WINDOW, client, nullptr, window, nullptr, {});
}

WP<CScreenshareSession> CScreenshareManager::getManagedSession(wl_client* client, SP<CWorkspaceCaptureSource> workspace) {
    return getManagedSession(SHARE_WORKSPACE, client, nullptr, nullptr, workspace, {});
}

WP<CScreenshareSession> CScreenshareManager::getManagedSession(eScreenshareType type, wl_client* client, PHLMONITOR monitor, PHLWINDOW window, SP<CWorkspaceCaptureSource> ws,
                                                               CBox captureBox) {
    if (type == SHARE_NONE)
        return {};

    auto it = std::ranges::find_if(m_managedSessions, [&](const auto& session) {
        if (session->m_session->m_client != client || session->m_session->m_type != type)
            return false;

        switch (type) {
            case SHARE_MONITOR: return session->m_session->m_monitor == monitor;
            case SHARE_WINDOW: return session->m_session->m_window == window;
            case SHARE_WORKSPACE: return session->m_session->m_workspace == ws;
            case SHARE_REGION: return session->m_session->m_monitor == monitor && session->m_session->m_requestedBox == captureBox;
            case SHARE_NONE:
            default: return false;
        }

        return false;
    });

    if (it == m_managedSessions.end()) {
        UP<CScreenshareSession> session;
        switch (type) {
            case SHARE_MONITOR: session = UP<CScreenshareSession>(new CScreenshareSession(monitor, client)); break;
            case SHARE_WINDOW: session = UP<CScreenshareSession>(new CScreenshareSession(window, client)); break;
            case SHARE_WORKSPACE: session = UP<CScreenshareSession>(new CScreenshareSession(ws, client)); break;
            case SHARE_REGION: session = UP<CScreenshareSession>(new CScreenshareSession(monitor, captureBox, client)); break;
            case SHARE_NONE:
            default: return {};
        }

        if (!session->isActive())
            return {};

        session->m_self = session;
        m_sessions.emplace_back(session);

        it = m_managedSessions.emplace(m_managedSessions.end(), makeUnique<SManagedSession>(std::move(session)));

        auto& managed            = *it;
        managed->stoppedListener = managed->m_session->m_events.stopped.listen([managed = WP<SManagedSession>(managed)]() {
            if (!managed)
                return;

            const auto& session = managed->m_session;
            std::erase_if(Screenshare::mgr()->m_managedSessions, [&session](const auto& s) { return s && s->m_session.get() == session.get(); });
        });
    }

    return (*it)->m_session;
}

bool CScreenshareManager::isOutputBeingSSd(PHLMONITOR monitor) {
    return std::ranges::any_of(m_sessions, [monitor](const auto& s) {
        if (!s)
            return false;
        return s->isActive() && (s->m_type == SHARE_MONITOR || s->m_type == SHARE_REGION) && s->m_monitor == monitor;
    });
}

bool CScreenshareManager::isOutputDSBlocked(PHLMONITOR monitor) {
    const auto matchesBorrowedVisibleMonitor = [&](const CScreenshareSession& session) {
        if (!session.isBorrowedAgentDesktop())
            return false;
        const auto SESSION_MON = session.monitor();
        const auto BORROW_WS   = SESSION_MON ? Actors::borrowWorkspace(SESSION_MON->m_actor) : nullptr;
        return BORROW_WS && BORROW_WS->visible() && BORROW_WS->m_monitor.lock() == monitor;
    };

    if (std::ranges::any_of(m_pendingFrames, [&](const auto& frame) {
            if (!frame || frame->done() || !frame->m_shared || !frame->m_session)
                return false;
            if (matchesBorrowedVisibleMonitor(*frame->m_session))
                return true;
            return (frame->m_session->m_type == SHARE_WINDOW || frame->m_session->m_type == SHARE_WORKSPACE) && frame->m_session->monitor() == monitor;
        }))
        return true;

    return std::ranges::any_of(m_sessions, [&](const auto& s) {
        if (!s || !s->isActive() || s->isStale())
            return false;
        return s->monitor() == monitor || matchesBorrowedVisibleMonitor(*s);
    });
}

bool CScreenshareManager::outputNeedsCopyFB(PHLMONITOR monitor) {
    return outputCopyFBState(monitor).needsCopyFB();
}

CScreenshareManager::SOutputCopyFBState CScreenshareManager::outputCopyFBState(PHLMONITOR monitor) {
    SOutputCopyFBState state;

    for (const auto& session : m_sessions) {
        if (!session || !session->isActive() || session->isBorrowedAgentDesktop() || (session->m_type != SHARE_MONITOR && session->m_type != SHARE_REGION) ||
            session->m_monitor != monitor)
            continue;

        state.activeSessions++;
        if (session->m_sharing)
            state.sharingSessions++;

        if (session->m_type == SHARE_MONITOR)
            state.monitorSessions++;
        else if (session->m_type == SHARE_REGION)
            state.regionSessions++;
    }

    for (const auto& frame : m_pendingFrames) {
        if (!frame || frame->done() || !frame->m_shared || !frame->m_session || frame->m_session->isBorrowedAgentDesktop() || frame->m_session->monitor() != monitor)
            continue;

        if (frame->m_session->m_type == SHARE_MONITOR) {
            state.pendingFrames++;
            state.pendingMonitorFrames++;
        } else if (frame->m_session->m_type == SHARE_REGION) {
            state.pendingFrames++;
            state.pendingRegionFrames++;
        }
    }

    return state;
}

bool CScreenshareManager::needsWorkspaceCaptureSnapshot(PHLWINDOW window) const {
    if (!window || !window->mapped() || window->isHidden() || (window->m_ruleApplicator && window->m_ruleApplicator->noScreenShare().valueOrDefault()))
        return false;

    const auto MONITOR = window->presentation().monitor();
    if (!MONITOR)
        return false;

    const auto includesWindow = [&](const WP<CScreenshareSession>& session) {
        if (!session || !session->isActive())
            return false;

        if (session->isBorrowedAgentDesktop()) {
            const auto SESSION_MON = session->monitor();
            const auto BORROW_WS   = SESSION_MON ? Actors::borrowWorkspace(SESSION_MON->m_actor) : nullptr;
            if (!BORROW_WS || BORROW_WS->m_monitor.lock() != MONITOR || window->presentation().workspace() != BORROW_WS)
                return false;

            return g_pDynamicPermissionManager &&
                g_pDynamicPermissionManager->clientPermissionMode(session->m_client, PERMISSION_TYPE_SCREENCOPY) == PERMISSION_RULE_ALLOW_MODE_ALLOW;
        }

        if (session->m_type != SHARE_WORKSPACE || !session->m_workspace)
            return false;

        const auto WORKSPACE = session->m_workspace->workspace();
        if (!WORKSPACE || session->monitor() != MONITOR)
            return false;

        if (window->presentation().workspace() != WORKSPACE &&
            !(session->m_workspace->mode() == HYPRLAND_WORKSPACE_IMAGE_CAPTURE_SOURCE_MANAGER_V1_CAPTURE_MODE_EVERYTHING &&
              (window->m_state & Desktop::View::WINDOW_STATE_PINNED) && window->isFloating()))
            return false;

        return g_pDynamicPermissionManager && g_pDynamicPermissionManager->clientPermissionMode(session->m_client, PERMISSION_TYPE_SCREENCOPY) == PERMISSION_RULE_ALLOW_MODE_ALLOW;
    };

    // Fresh sessions are not stale yet, but only actual copies set m_sharing.
    for (const auto& session : m_sessions) {
        if (session && session->m_sharing && includesWindow(session))
            return true;
    }

    return std::ranges::any_of(m_pendingFrames, [&](const auto& frame) { return frame && frame->m_shared && !frame->done() && includesWindow(frame->m_session); });
}

bool CScreenshareManager::isBorrowedWorkspaceCaptured(const PHLWORKSPACE& workspace) const {
    if (!workspace)
        return false;

    const auto capturesWorkspace = [&](const WP<CScreenshareSession>& session) {
        if (!session || !session->isBorrowedAgentDesktop())
            return false;
        const auto SESSION_MON = session->monitor();
        return SESSION_MON && Actors::borrowWorkspace(SESSION_MON->m_actor) == workspace;
    };

    for (const auto& session : m_sessions) {
        if (session && session->m_sharing && capturesWorkspace(session))
            return true;
    }

    return std::ranges::any_of(m_pendingFrames, [&](const auto& frame) { return frame && frame->m_shared && !frame->done() && capturesWorkspace(frame->m_session); });
}

void CScreenshareManager::onBorrowedWorkspaceChanged(const PHLWORKSPACE& workspace) {
    if (!workspace || workspace->visible())
        return;

    for (const auto& session : m_sessions) {
        if (!session || !session->isBorrowedAgentDesktop())
            continue;

        const auto AGENT_MON = session->monitor();
        if (!AGENT_MON || Actors::borrowWorkspace(AGENT_MON->m_actor) != workspace)
            continue;

        session->m_borrowedDirty = true;

        const bool HAS_PENDING = std::ranges::any_of(m_pendingFrames, [&](const auto& frame) { return frame && frame->m_shared && !frame->done() && frame->m_session == session; });
        if (!session->m_sharing && !HAS_PENDING)
            continue;

        AGENT_MON->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_NEEDS_FRAME);
        if (g_pHyprRenderer)
            g_pHyprRenderer->damageMonitor(AGENT_MON);
    }
}

void CScreenshareManager::onAgentDesktopBorrowChanged(Actors::ActorID agent) {
    const auto AGENT_MON = Actors::monitorOf(agent);
    if (AGENT_MON && AGENT_MON->resources())
        AGENT_MON->resources()->invalidateMirrorFB();

    const bool BORROWED     = Actors::desktopBorrowed(agent);
    bool       needsRefresh = false;

    for (const auto& session : m_sessions) {
        if (!session || !session->isActive() || (session->m_type != SHARE_MONITOR && session->m_type != SHARE_REGION))
            continue;

        if (session->monitor() != AGENT_MON)
            continue;

        session->m_borrowedDirty = true;
        if (!BORROWED && session->m_borrowFB && session->m_borrowFB->isAllocated())
            session->m_borrowFB->release();

        const bool HAS_PENDING = std::ranges::any_of(m_pendingFrames, [&](const auto& frame) { return frame && frame->m_shared && !frame->done() && frame->m_session == session; });
        if (session->m_sharing || HAS_PENDING)
            needsRefresh = true;
    }

    if (AGENT_MON && needsRefresh) {
        AGENT_MON->scheduleFrame(Aquamarine::IOutput::AQ_SCHEDULE_NEEDS_FRAME);
        if (g_pHyprRenderer)
            g_pHyprRenderer->damageMonitor(AGENT_MON);
    }

    if (Desktop::globalWindowController())
        Desktop::globalWindowController()->updateSuspendedStates();
}

CScreenshareManager::SManagedSession::SManagedSession(UP<CScreenshareSession>&& session) : m_session(std::move(session)) {
    // a new client can get a freed client's address and inherit its managed session.
    // stop on client destroy so that we never inherit a stale one, as it won't block DS.
    wl_list_init(&clientDestroyListener.link);
    clientDestroyListener.notify = [](wl_listener* listener, void* data) {
        SManagedSession* managed = wl_container_of(listener, managed, clientDestroyListener);
        wl_list_remove(&listener->link);
        wl_list_init(&listener->link);
        managed->m_session->stop();
    };

    if (m_session->m_client)
        wl_client_add_destroy_listener(m_session->m_client, &clientDestroyListener);
}

CScreenshareManager::SManagedSession::~SManagedSession() {
    wl_list_remove(&clientDestroyListener.link);
}

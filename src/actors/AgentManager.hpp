#pragma once

#include <expected>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "ActorTypes.hpp"
#include "../desktop/DesktopTypes.hpp"
#include "../helpers/math/Math.hpp"
#include "../helpers/memory/Memory.hpp"
#include "../helpers/signal/Signal.hpp"

struct wl_client;
class CWLOutputResource;
class CWLOutputProtocol;

namespace IPC::Socket2 {
    struct SEvent;
}

namespace Actors {
    class CAgentSeat;
    class CAgentIPC;

    /*
        Runs everything agents have that the human seat code does not know about:

         - one headless monitor per agent (AGENT-NNN), created at startup,
         - one agent seat per agent, driven by the agent's virtual devices,
         - one IPC directory per agent, so stock hyprctl can talk to the agent's desktop,
         - borrowing: the human can take over an agent's whole desktop, and give it back later.

        While an agent's desktop is borrowed, the human controls every client of the agent that
        opens a window: the ones that had windows when the borrow began, and every one that opens
        its first window later. Their windows live on a human workspace and get human input,
        exactly like human windows. They open on the agent's borrow workspace (A1 for agent-001);
        after that they move like any human window. Clients that never open a window, such as a
        virtual keyboard or a screen capture, stay with the agent. A borrowed client still
        belongs to the agent (its owner does not change), so it still cannot see human outputs.
        It gets private proxy wl_output globals for the human monitors instead, whose audience is
        that one client.
    */
    class CAgentManager {
      public:
        CAgentManager();
        ~CAgentManager();

        CAgentManager(const CAgentManager&)            = delete;
        CAgentManager& operator=(const CAgentManager&) = delete;

        // Creates the agent monitors and IPC sockets. Called once, after the backend started.
        void start();

        // The agent's seat, or nullptr if the actor is not an agent.
        CAgentSeat*                      seat(ActorID actor) const;
        PHLMONITOR                       monitorFor(ActorID actor) const;
        PHLWORKSPACE                     workspaceFor(ActorID actor) const;

        std::expected<void, std::string> borrowDesktop(ActorID agent);
        std::expected<void, std::string> returnDesktop(ActorID agent);
        bool                             isBorrowed(const wl_client* client) const;

        // The human workspace that holds the windows borrowed from an agent, for example A1.
        // With create, a missing one is made on the human's focused monitor.
        PHLWORKSPACE borrowWorkspace(ActorID agent, bool create);
        // Where a new window of a borrowed desktop opens: with its parent if it has one the human
        // controls, else on the borrow workspace. nullptr for any other window.
        PHLWORKSPACE                       borrowTargetOf(const PHLWINDOW& window, bool create = true);
        void                               rememberBorrowedWindow(const PHLWINDOW& window);

        std::vector<SP<CWLOutputResource>> proxyOutputResources(const PHLMONITOR& monitor, wl_client* client) const;

        // Sends an event to the agent's socket2.
        void postEvent(ActorID actor, const IPC::Socket2::SEvent& event);

      private:
        struct SProxyOutput {
            SP<CWLOutputProtocol> output;
            PHLMONITORREF         monitor;
        };

        // A window as it was on the agent's desktop, floating or tiled and with its tags, for the
        // return to give it back that way: the human's workspaces may float it, and the human's
        // config may tag it.
        struct SAgentWindow {
            PHLWINDOWREF          window;
            bool                  floating = false;
            std::set<std::string> tags;
        };

        struct SBorrow {
            wl_client*                client = nullptr;
            ActorID                   owner  = HUMAN_ACTOR_ID;
            std::vector<SProxyOutput> outputs;
            std::vector<SAgentWindow> windows;
        };

        SBorrow*                                    borrowOf(const wl_client* client);
        std::vector<PHLWINDOW>                      windowsOf(const wl_client* client) const;
        void                                        moveClientWindows(const wl_client* client, const PHLWORKSPACE& workspace);
        bool                                        borrowClient(wl_client* client, ActorID owner);
        bool                                        returnClient(wl_client* client, ActorID owner, const PHLWORKSPACE& workspace);
        void                                        addProxyOutput(SBorrow& borrow, const PHLMONITOR& monitor);
        void                                        removeProxyOutputs(SBorrow& borrow, const PHLMONITOR& onlyMonitor = nullptr);
        void                                        rememberWindow(SBorrow& borrow, const PHLWINDOW& window);
        void                                        restoreWindow(const SAgentWindow& agentWindow, ActorID owner);

        void                                        onMonitorAdded(const PHLMONITOR& monitor);
        void                                        onMonitorRemoved(const PHLMONITOR& monitor);
        void                                        onClientDestroyed(wl_client* client);
        void                                        onWindowCreated(const PHLWINDOW& window);
        void                                        onWindowOpened(const PHLWINDOW& window);
        void                                        postDesktopEvent(ActorID agent, const std::string& event);

        std::unordered_map<ActorID, UP<CAgentSeat>> m_seats;
        std::unordered_map<ActorID, UP<CAgentIPC>>  m_ipc;
        std::unordered_map<ActorID, PHLWINDOWREF>   m_agentFocus;
        std::vector<SBorrow>                        m_borrows;
        bool                                        m_started = false;

        struct {
            CHyprSignalListener monitorAdded;
            CHyprSignalListener monitorRemoved;
            CHyprSignalListener clientDestroyed;
            CHyprSignalListener windowCreated;
            CHyprSignalListener windowOpened;
        } m_listeners;
    };
}

inline UP<Actors::CAgentManager> g_pAgentManager;

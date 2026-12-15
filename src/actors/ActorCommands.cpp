#include "Actors.hpp"

#include "ActorRegistry.hpp"
#include "AgentManager.hpp"

#include "../helpers/MiscFunctions.hpp"
#include "../ipc/s1/S1.hpp"

#include <hyprutils/string/VarList.hpp>

#include <format>

using namespace Actors;
using namespace IPC::Socket1;
using namespace Hyprutils::String;

// hyprctl actors: every actor with its Wayland socket, how many clients it has, and whether the
// human borrowed its desktop.
static SResponse actorsRequest(const SRequest& request) {
    const bool JSON = request.format == FORMAT_JSON;
    if (!g_pActorRegistry)
        return JSON ? "[]" : "actors are unavailable";

    std::string result;
    if (JSON) {
        result += "[";
        for (const auto& actor : g_pActorRegistry->actors()) {
            result += std::format(
                R"#(
{{
    "id": {},
    "kind": "{}",
    "name": "{}",
    "waylandSocket": "{}",
    "clients": {},
    "borrowed": {}
}},)#",
                actor.id, actorKindToString(actor.kind), escapeJSONStrings(actor.name), escapeJSONStrings(actor.waylandSocket), g_pActorRegistry->clientCount(actor.id),
                g_pActorRegistry->desktopBorrowed(actor.id) ? "true" : "false");
        }

        if (result.ends_with(','))
            result.pop_back();
        result += "]";
        return result;
    }

    for (const auto& actor : g_pActorRegistry->actors()) {
        result += std::format("Actor {} ({}):\n\tkind: {}\n\twaylandSocket: {}\n\tclients: {}\n\tborrowed: {}\n\n", actor.name, actor.id, actorKindToString(actor.kind),
                              actor.waylandSocket, g_pActorRegistry->clientCount(actor.id), sc<int>(g_pActorRegistry->desktopBorrowed(actor.id)));
    }

    return result;
}

// hyprctl actor borrow <agent> and hyprctl actor return <agent>, for example agent-001: the
// human takes the agent's whole desktop, or gives it back.
static SResponse actorRequest(const SRequest& request) {
    CVarList   vars(request.command, 0, ' ');

    const auto RESULT = [&request](const std::expected<void, std::string>& result) -> SResponse {
        if (request.format == FORMAT_JSON)
            return result ? R"({"ok": true})" : std::format(R"({{"ok": false, "error": "{}"}})", escapeJSONStrings(result.error()));
        return result ? "ok" : result.error();
    };

    if (vars.size() != 3 || (vars[1] != "borrow" && vars[1] != "return"))
        return RESULT(std::unexpected("usage: actor borrow|return <agent>"));

    if (!g_pAgentManager || !g_pActorRegistry)
        return RESULT(std::unexpected("there are no agents"));

    const auto ACTOR = g_pActorRegistry->actorByName(vars[2]);
    if (!ACTOR || ACTOR->kind != eActorKind::AGENT)
        return RESULT(std::unexpected(std::format("no agent {}", vars[2])));

    return RESULT(vars[1] == "borrow" ? g_pAgentManager->borrowDesktop(ACTOR->id) : g_pAgentManager->returnDesktop(ACTOR->id));
}

void Actors::registerCommands(CSocket1& socket) {
    socket.registerCommand({.name = "actors", .match = COMMAND_MATCH_EXACT, .handler = actorsRequest});
    socket.registerCommand({.name = "actor ", .match = COMMAND_MATCH_PREFIX, .handler = actorRequest});
}

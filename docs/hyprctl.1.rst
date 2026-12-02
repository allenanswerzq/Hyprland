:title: hyprctl(1)
:author: Vaxerski <*https://github.com/vaxerski*>

NAME
====

hyprctl - Utility for controlling parts of Hyprland from a CLI or a script

SYNOPSIS
========

**hyprctl** [*(opt)flags*] [**command**] [*(opt)args*]

DESCRIPTION
===========

**hyprctl** is a utility for controlling some parts of the compositor from a CLI or a script.

CONTROL COMMANDS
================

**dispatch**

    Call a dispatcher with an argument.

    An argument must be present.
    For dispatchers without parameters it can be anything.

    Returns: *ok* on success, and an error message on failure.

    Examples:
        **hyprctl** *dispatch "hl.dsp.exec_cmd('kitty')"*

        **hyprctl** *dispatch "hl.dsp.window.close()"*

**eval**

    Evaluate arbitrary Lua expressions dynamically when using a Lua-based config provider.

    Returns: *ok* on success, and an error message on failure.

    Examples:
        **hyprctl** *eval 'hl.bind("SUPER + SHIFT + Q", hl.dsp.exec_cmd("firefox"))'*

        **hyprctl** *eval 'hl.config({ general = { border_size = 10 } })'*

**repl**

    When a Lua expression is provided, works like **eval**, but prints the result of the expression rather than *ok*.
    When no argument is provided, enters an interactive read-evaluate-print loop (REPL), useful for interactive testing and debugging.

    Returns: Lua expression result, or enters interactive mode if no expression is given.

    Examples:
        **hyprctl** *repl 'hl.get_cursor_pos()'*

        **hyprctl** *repl*
        > print("stuff")
        stuff
        >

**reload**

    Force a reload of the config file.

**kill**

    Enter kill mode, where you can kill an app by clicking on it.
    You can exit by pressing ESCAPE.

**actor** borrow|return *agent*

    Borrows an agent's whole desktop for the human, or returns it to the
    agent. *agent* is an agent's name, for example agent-001. While the
    desktop is borrowed, every window of the agent, including the ones it
    opens later, behaves like a human window and opens on the workspace
    A1 (for agent-001). Clients that open no window stay with the agent.

**embed** *window* *host* *x* *y* *width* *height* *sourceX* *sourceY*

    Shows *window* inside *host*, in the box *x*, *y*, *width*, *height* of
    the host. The point *sourceX*, *sourceY* of the window lands at the box's
    top left corner. Numbers are logical pixels. Input is not forwarded.

**unembed** *window*

    Stops showing *window* inside its host.

INFO COMMANDS
=============

**version**

    Prints the Hyprland version, flags, commit and branch of build.

**monitors**

    Lists all the outputs with their properties.

**workspaces**

    Lists all workspaces with their properties.

**clients**

    Lists all windows with their properties.

**actors**

    Lists the human, agents, Wayland sockets, connected client counts, and
    whether each agent's desktop is borrowed.

**devices**

    Lists all connected input devices.

**activewindow**

    Returns the active window name.

**layers**

    Lists all the layers.

**splash**

    Returns the current random splash.

**status**

    Returns internal status information like config format or backend.

OPTIONS
=======

**--batch**

    Specify a batch of commands to execute.

    Example:
        **hyprctl** *--batch 'eval hl.config({ ["general.border_size"] = 2 }) ; repl hl.get_active_window().title"*

        *;* separates the commands.

**-j**

    Outputs information in JSON.

BUGS
====

Submit bug reports and request features online at:
    <*https://github.com/hyprwm/Hyprland/issues*>

SEE ALSO
========

Sources at: <*https://github.com/hyprwm/Hyprland*>

COPYRIGHT
=========

Copyright (c) 2022, vaxerski

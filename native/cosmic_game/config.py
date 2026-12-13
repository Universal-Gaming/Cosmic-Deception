def can_build(env, platform):
    return platform == "windows" and env["target"] != "editor"


def configure(env):
    env.module_add_dependencies("cosmic_game", ["freetype", "svg", "text_system_fallback"])

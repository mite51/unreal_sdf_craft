"""Exercise Tree Lab in an editor commandlet with an unused bake name."""
from pathlib import Path
import secrets
import unreal as ue

world = ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world()
directory = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_saved_dir())) / "TreeLab"
seed = secrets.randbelow(1000000000)
while (directory / f"10-{seed}.treebake").exists():
    seed += 1

def lab(args):
    ue.SystemLibrary.execute_console_command(world, "Sdf.TreeLab " + args)

lab(f"0 2 {seed} single guides bake")
assert (directory / f"10-{seed}.treebake").stat().st_size > 100
lab("1 2 137 species")
lab("0 2 137 ages guides")
lab("3 2 137 seeds")
lab("clear")
ue.log("Tree Lab smoke passed")

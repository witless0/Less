# 14. Project: build a small combat system

[Previous](13-standard-library-and-games.md) · [Course index](../tutorial.md)

This console exercise keeps the game rules in one module and presentation in another. Later, you can call the same combat code from a graphical loop.

Save this as `combat.les`.

<!-- course-example: {"file": "combat.les", "mode": "module"} -->
```less
export struct Fighter {
    string name;
    int health;
};

export int strike(Fighter& target, int damage) {
    if damage <= 0 { return target.health; }
    target.health = target.health > damage ? target.health - damage : 0;
    return target.health;
}
```

Save this as `arena.les` beside `combat.les`.

<!-- course-example: {"file": "arena.les", "stdout": "Slime has 8 health.\nSlime has 5 health.\nSlime has 0 health.\nVictory!"} -->
```less
import std.console as console;
import combat as combat;

int main() {
    Fighter slime("Slime", 12);
    int[] damage = {4, 3, 8};

    for hit in damage {
        int health = combat.strike(slime, hit);
        console.writeLine($"{slime.name} has {health} health.");
        if health == 0 {
            console.writeLine("Victory!");
            break;
        }
    }
    return 0;
}
```

```powershell
.\build\lessc.exe run arena.les -I library -o build\arena.exe
```

```text
Slime has 8 health.
Slime has 5 health.
Slime has 0 health.
Victory!
```

`export` makes a declaration available to other modules. `import combat as combat;` loads the adjacent `combat.les`, exposes its exported names, and gives you the `combat` qualifier. The arena changes the original fighter through a mutable borrow.

Use `import combat as rules;` to give the module a shorter qualifier. Use `import { Fighter, strike } from combat;` when the source should name each imported declaration. The file's containing directory and configured `-I` roots determine which module is loaded. Imports are resolved before native linking, and import cycles are diagnosed by the compiler.

**Extend it.** Give the fighter armor, add a healing turn, and test both. Then run the graphical [game example](../../examples/game.les) and find the boundaries between input polling, fixed-step simulation, and rendering. The [game development guide](../game-development.md) explains each stage.
## Test the game rules separately

Save as `combat_tests.les` beside the two game modules.

<!-- course-example: {"file": "combat_tests.les", "mode": "test"} -->
```less
import std.testing as testing;
import combat as combat;

test "a hit updates the fighter" {
    Fighter slime("Slime", 12);
    testing.expectEqual(combat.strike(slime, 4), 8);
    testing.expectEqual(slime.health, 8);
}

test "health never goes below zero" {
    Fighter slime("Slime", 2);
    testing.expectEqual(combat.strike(slime, 10), 0);
}
```

```powershell
.\build\lessc.exe test combat_tests.les -I library -o build\combat-tests.exe
```

A test checks the rules without needing a window or a keyboard. Keep the simulation module independent of presentation so you can add tests for armor, critical hits, effects, and save migration.

## Plan the next iteration

1. Add armor. Subtract armor from damage and keep the effective damage at zero or higher.
2. Add a `Heal(int amount)` action using a tagged enum. Cap health at a declared maximum.
3. Replace the fixed hit list with input read from `std.console`. Handle missing input and invalid values.
4. Drive the same rules from the [window example](../../examples/game.les). Put game state updates inside the fixed-step loop.
5. Try storing classes derived from `GameItem` in a single owning collection and inspect their live handles using [type queries](12-reflection-and-annotations.md).

For a project with more modules and resources, the [native build guide](../native-build.md#projects-and-archives) explains `less.toml`, local dependencies, object units, and packaging.

---

[Previous](13-standard-library-and-games.md) · [Course index](../tutorial.md)

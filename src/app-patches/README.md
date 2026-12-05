# Application menu patches

Some applications export a broken DBus menu (for example, Unity marks plain
commands as disabled and checkable). Patches here normalize the imported
`QAction`s without adding app-specific branches to `appmenumodel.cpp`. When the
DBusMenu export itself is unusable, a patch can also provide a replacement menu
built from another API.

## How it works

`AppMenuModel` keeps the registry returned by `createAppMenuPatches()`, selects
the first patch whose `matches()` accepts the active window, and applies it to
every imported submenu action. It also:

- walks lazily populated submenus on every importer `menuUpdated()`;
- re-applies the patch when an action's `changed()` signal fires;
- guards against recursion while a patch is being applied;
- lets an active patch replace the whole menu through `providesMenu()` and
  `createMenu()`, owning it for the model and falling back to the importer if
  the provider returns nothing;
- lets a patch opt out of eager menu announcements through `announcesMenus()`
  when the exporter misinterprets the DBusMenu `"opened"` event (Firefox-based
  apps such as Zotero and Firefox then re-export the menubar in a loop). Eager
  updates only refresh layouts (recursively, so nested submenus are preloaded),
  and opening a menu sends just the `"opened"` event;
- lets a patch opt out of placeholder priming through `primesDynamicMenus()`.
  Zotero builds lazy submenus on `AboutToShow`, so placeholders are primed once
  after the preload settles. Firefox ignores `AboutToShow` and builds them from
  `"opened"` when the user opens the menu, so priming is disabled there.

Only one patch is active at a time.

## Adding a patch

1. Create a subfolder (for example `src/app-patches/<app>/`) with a class
   deriving from `AppMenuPatch`. See `unity/` for a complete example.
2. Implement:
   - `id()` — short name;
   - `matches(const AppMenuPatchContext &)` — match normalized app id/name;
   - `apply(QAction *)` — idempotent per-action normalization;
   - optionally `providesMenu()`/`createMenu()` if the DBusMenu export cannot
     be used at all;
   - optionally `announcesMenus()` returning false when the exporter re-exports
     continuously after the importer announces a menu (Firefox/Zotero);
   - optionally `primesDynamicMenus()` returning false when the exporter does
     not build placeholder submenus on `AboutToShow` (Firefox);
   - optionally `menuIdentity()` so a provider menu is only rebuilt when the
     underlying source changes. Keep it cheap and app-scoped (e.g. the
     process id): keying on transient window/bus objects rebuilds the whole
     menu while the user has it open.
3. Register the class in `src/app-patches/apppatches.cpp`.
4. Add the new `.cpp` and `.h` to `CPP_SOURCES` in `CMakeLists.txt`.

/* The few facts about the game the runtime needs: executable name, the Windows folder it pretends to live in, the
 * default install folder and the name of our own data folder.
 * What it does not do: hold any game logic (the lifted code is the game).
 */
#ifndef GAME_H
#define GAME_H

#define GAME_EXE "ShovelKnight.exe"
#define GAME_WIN_DIR "C:\\ShovelKnight"           /* the game folder as the game sees it */
#define GAME_WIN_DIR_LEN 15
#define GAME_TITLE "Shovel Knight: Treasure Trove"
#define GAME_DATA_NAME "shovel-knight-pc"        /* ~/.local/share/<this>: saves, settings, copies */
#define GAME_ENV "SK_GAME"                         /* environment variable with the install folder */
#define GAME_DEFAULT_DIR "/Documentos/Projetos/Recomps/NOVOS/ShovelKnight-PC/game"   /* under $HOME */

#endif

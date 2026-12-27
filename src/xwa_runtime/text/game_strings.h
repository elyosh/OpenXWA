#ifndef XWA_RUNTIME_TEXT_GAME_STRINGS_H
#define XWA_RUNTIME_TEXT_GAME_STRINGS_H

/* Loads STRINGS.TXT into the tables of string_table.h. The port uses this
 * instead of StringTable_LoadGameStrings:
 *
 *  - a missing or short file returns an error instead of ending the game;
 *  - the goal texts for feminine and neuter craft are read even when no stock
 *    craft needs them, because a mod can change the gender of a craft;
 *  - the messages that the port adds follow the stock messages. */

#ifdef __cplusplus
extern "C" {
#endif

/* Returns 0, or another value when the file can't be used. g_stringDataHandle
 * must hold a buffer before the call. */
int XwaGameStrings_Load(void);

#ifdef __cplusplus
}
#endif

#endif

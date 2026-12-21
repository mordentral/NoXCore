// The Westwood Online logins a player has saved. On Windows they are where WOLAPI.dll (the game's
// online login screen, wolapi.wnd) keeps them, in HKEY_CLASSES_ROOT: keys Wchat\Nick<n>\Nick and
// Wchat\Nick<n>\Pass, each holding its string as the key's default value (WOLAPI's SetNick /
// GetNick), the password as apgar encodes it (lobby/xwis.hpp). Slots 1-128 are the login
// list; slot 129 is the one used for a login that isn't kept. A joining client sends the nick as
// its account name, as the game does when its player is logged in.
//
// Older guesses put them under SOFTWARE\Westwood\WOLAPI\Wchat (and its VirtualStore copies);
// savedOnlineNicks still reads those.
//
// Elsewhere there is no registry: the same slots are kept in a text file only its owner may read
// (setLoginFile), a line a slot: the slot's number (1-129), the nick and the encoded password,
// a tab between them.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace nox::io {

/// The login list's slots (Wchat\Nick1 to Nick128).
inline constexpr int kSavedLoginSlots = 128;
/// The slot of a login that isn't kept (Wchat\Nick129: the game logs in through it).
inline constexpr int kUnsavedLoginSlot = 128;

struct SavedLogin {
    std::string nick;
    std::string password; ///< apgar-encoded; empty if the password wasn't saved
};

/// The file the logins are kept in off Windows (the program's settings folder's), set once at the
/// start; until then there are none and none can be saved. Windows keeps them in the registry.
void setLoginFile(std::filesystem::path file);

/// The slots 1-129 (index 0 is Wchat\Nick1), empty where nothing is saved.
std::vector<SavedLogin> savedLogins();

/// Writes slot `index` (0-128) for this user (Windows: HKEY_CURRENT_USER\Software\Classes, which
/// HKEY_CLASSES_ROOT shows the game too). False if it couldn't.
bool saveLogin(int index, const SavedLogin& login);

/// The saved nicks of the login list, in its order (the first is the one the login screen
/// offers first); empty when there are none.
std::vector<std::string> savedOnlineNicks();

/// The login file's slots (savedLogins off Windows): 129 of them; a line that isn't one is left out.
std::vector<SavedLogin> readLoginFile(const std::filesystem::path& file);
/// Slot `index` (0-128) set in the login file, the others kept, the file its owner's alone to read
/// (saveLogin off Windows). False, the file as it was, if it couldn't be written.
bool writeLoginFile(const std::filesystem::path& file, int index, const SavedLogin& login);

} // namespace nox::io

// ilanaModule: groups saved to the library. A saved group is a small patch
// (Patch::extractGroup) in its own file, Documents/ilanaModule/Groups/
// <name>.ilmgroup; the canvas library lists them under SAVED GROUPS and
// drops one in as a copy (Patch::insert).
#pragma once

#include "Patch.h"

#include <string>
#include <vector>

namespace ilm::GroupLibrary
{
// The folder (tests point it somewhere else). Created on the first save.
std::string folder();
void setFolder (const std::string& path);

std::vector<std::string> names();  // sorted, without the extension
// Saves under the group's name (made safe for a file name; " 2", " 3" ...
// when taken). `savedAs` = the name it got.
bool save (const Patch& part, std::string& savedAs);
bool load (const std::string& name, Patch& out);
} // namespace ilm::GroupLibrary

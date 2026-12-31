// Aseprite    | Copyright (C) 2001-2015 David Capello
// LibreSprite | Copyright (C) 2021      LibreSprite contributors
// Besprited   | Copyright (C) 2026      Veritaware
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License version 2 as
// published by the Free Software Foundation.

/*
PaletteListBoxes are variants of ListBoxes that are only meant to show two kinds
of ListItem:
- its own PaletteListItem, which draws a name and a row of colors
- a LoadingItem, an indicator that the list is still being loaded

Since it is just a ui widget, it doesn't do much on its own and must be
populated. PaletteFileListBox is a variation that populates itself by looking
for palettes in the Filesystem.
*/

#pragma once

#include "app/res/resources_loader.h"
#include "base/injection.h"
#include "doc/palette.h"
#include "ui/listbox.h"
#include "ui/timer.h"

#include <utility>
#include <vector>

namespace app
{
class PaletteListBox : public ui::ListBox
{
public:
  PaletteListBox() = default;
  doc::Palette* selectedPalette();
  std::string selectedPaletteName();
  base::Signal1<void, doc::Palette*> PalChange;
  void addPalette(std::shared_ptr<doc::Palette> palette, const std::string& name);

  using NamedPalettes = std::vector<std::pair<std::string, std::shared_ptr<doc::Palette>>>;
  // Replaces the transient items listed above the ones added with addPalette()
  void setTopPalettes(const NamedPalettes& palettes);

protected:
  void setLoading(bool isLoading);
  virtual void onChange();

private:
  void updateItems();

  class LoadingItem;
  std::vector<ui::Widget*> m_topItems; // owned as children
  LoadingItem* m_loadingItem = nullptr;
};

class PaletteFileListBox : public PaletteListBox
{
public:
  PaletteFileListBox()
  {
    setLoading(true);
    m_resourcesLoader->load(
        [this](Resource palResource)
        {
          if (palResource)
          {
            addPalette(palResource.get<doc::Palette>(), palResource.name());
          }
          else
          {
            setLoading(false);
          }
        });
  }

private:
  inject<ResourcesLoader> m_resourcesLoader{"palette"};
};

} // namespace app

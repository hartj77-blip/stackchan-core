# Theme art

Everything the themes draw that the robot can't compute per frame (gel
highlights, glows, icons, desktops) is rendered here, from scratch: no
Apple or Microsoft artwork, icons, wallpapers or fonts.

```sh
./fetch_fonts.sh fonts                     # open fonts, not kept in git
python3 art.py out/art fonts               # skins, icons, backgrounds
python3 mock.py out/art fonts out/mock     # 320x240 mockups with live desk data
```

`mock.py` draws each screen the way the firmware does, so the mockups match
what ships. The design brief behind the four themes (Default, Aqua, Luna,
Terminal) is in the firmware CLAUDE.md under "UI themes".

# SuperDex Meta Teleop Pose Source

`USuperDexMetaTeleopPoseSource` drives the hands from the meta-teleop Quest app's hand stream
(`finger_joints`, UDP multicast), so hand teleop works without OpenXR or a PC-VR runtime, on Linux
and Windows. It produces poses on the OpenXR skeleton bot with the OpenXR pose source's helpers
(hand scale and pinch correction included), so every hand that works with the OpenXR source works
with this one.

## Quest app

The installed meta-teleop build ships with hand streaming off. Turn it on with
`scripts/patch_quest_hands_apk.py` in yubi-arm-teleop (then repackage, sign and install it; see
that script). The app streams both hands at 30 Hz by default.

## Network

- Quest and PC on the same LAN. The app multicasts to `224.1.1.1:50002`; allow inbound UDP 50002
  (and IP fragments: each packet is 1475 bytes and fragments) in the PC's firewall. The group is
  joined on the default-route interface.
- Optional: set the Quest's IP (`QuestAddress`) to have the source ask the app for `RateHz` (default
  60) on its control channel, `:50040`, every 5 s. Keep VPN apps off on the Quest, or it drops these
  packets (yubi-arm-teleop `notes/meta-teleop-app-issues.md`).
- Settings: Project Settings > Plugins > SuperDex Meta Teleop Pose Source, or in
  `Config/DefaultGame.ini`:

  ```ini
  [/Script/SuperDexMetaTeleopPoseSource.SuperDexMetaTeleopPoseSourceSettings]
  bEnabled=True
  Group=224.1.1.1
  Port=50002
  QuestAddress=192.168.50.42
  RateHz=60
  ```

## Selecting it

Enable the plugin in the project. At world start the source adds itself to the level's
`SuperDexPlayerStart` pose source lists for both hands:

- first, so it is the default, when no XR headset is active (a desktop session, e.g. on Linux);
- last when one is (OpenXR stays the default); cycle to it with Ctrl+S (left) and Alt+S (right).

`bEnabled=False` leaves it out entirely. While it runs, the log (`LogSuperDexMetaTeleop`) reports
every 5 s the packet rate, the sender, and per hand the wrist, hand scale and how far the posed
bot's finger tips land from the streamed ones (thumb to little: a few centimeters at most when the
frames are read right, much more when they are not).

## Where the operator stands

The Quest's tracking origin (its floor-level origin, set by the headset's recenter) is the pawn's
VrRoot: the floor under the pawn, with the Quest's forward along the pawn's forward. Move the
operator space with Shift+WASD (translate), Shift+QE (rotate) and Shift+XZ (height); Space is the clutch.

## Frames

The app sends Unity coordinates (left-handed, +Y up, +Z forward, meters). `MetaTeleopProtocol.h`
derives the conversion: positions become (z, x, y) x 100, rotations (qz, qx, qy, qw). This assumes
the app's joint rotations are Meta's OpenXR hand skeleton with Unity's usual Z flip, which makes them
exactly what UE's OpenXR plugin reports; the tip errors in the log check this against a live stream.

# Changelog

User-facing release notes for the Round switch. One `### <version> — <date>` heading per `FIRMWARE_VERSION`, written in the same commit that bumps `FIRMWARE_VERSION`, in the wording of the person using the switch. CI sends the entry for the built version to the console with the upload.

Start a bullet with `Important: ` when the person must know or do something before or right after updating (a button to press, a setting to redo). The console shows those first, with an Important label, when Setup offers the update. Do not use it for new features.

### 0.21.1 — 2026-12-30

- The battery percentage now follows how long the switch really lasts on a charge, measured over a full charge of five and a half days. Before, it fell too fast in the first hours. Right after this update the percentage can change by a few points, up to about 12 with the battery nearly full; the battery itself lasts the same.
- The low-battery sign now appears about a day before the switch stops, and turns red about 10 hours before. The switch stops at the same battery charge as before.

### 0.21.0 — 2026-12-24

- The switch now tells the console its battery level at each check-in, so you can see there which Round needs a charge. While it sees a computer on USB it leaves the level out, because it reads too high. On a phone charger it can still read too high.
- When a weak battery made the switch limit its Wi-Fi power, charging it now removes that limit, on a computer or a charger: once the battery reads clearly higher than when the limit was set (10 points, or full) for 30 minutes. Before, the limit stayed until the next day or a restart.
- With that limit and a good Wi-Fi signal, the first failed request no longer raises the Wi-Fi power, which could make a weak battery drop the connection again. It rises after several failures.

### 0.20.2 — 2026-12-24

- The switch keeps much more of its fast memory free while it talks to your Bridge and to the console at the same time, for example right after it starts. You should not notice a difference.

### 0.20.1 — 2026-12-23

- Important: if this update stops with "not enough memory", install it over USB from Setup. The later ones no longer stop for that reason.
- An update from Switches no longer stops with "not enough memory" because the switch had just talked to your Bridge. It closes that connection first, and opens it again if the update fails.

### 0.20.0 — 2026-12-23

- You can restart the Round from the console, without opening it: press Restart in its details on the Switches page. It restarts at its next check-in and keeps its Wi-Fi, its Bridge, its pages and its settings. If its screen is dark, it stays dark.
- When you give a page another light in the console, the first tap on that page now looks at the new light first. Before, it could use what it knew about the old light and do the opposite of what you wanted.
- If the Bridge's answer is cut off while the Round reads your lights, rooms and scenes, the console keeps the last complete list. Before, the lights that had not arrived could disappear from the console.

### 0.19.1 — 2026-12-23

- When a Wi-Fi access point refuses the switch, for example while it starts again after a power cut, the switch tries the other access points of that network first. This could last up to a day even while the switch was on your home Wi-Fi. Now it ends there about five minutes after the last refusal: if the switch then has to connect again, the signal decides.

### 0.19.0 — 2026-12-23

- The switch now reports which Wi-Fi access point it is on, how long it was on each one and with what signal, and how long it was without Wi-Fi. In the console you can see whether it stays on a poor access point. It sends only the last part of an access point's address, never the full address.

### 0.18.2 — 2026-12-23

- If a tap fails while the Round's Wi-Fi signal is weak, for example after you carried it to another room, it looks for a closer access point right away and moves there, instead of waiting until you stop touching it.

### 0.18.1 — 2026-12-23

- When the Round moves to another Wi-Fi access point, it sets its transmit power from the new signal right away instead of keeping the power it needed on the old one. A request cut off by the move no longer makes it transmit more strongly afterwards.

### 0.18.0 — 2026-12-23

- The Round stays on your Wi-Fi more reliably on battery: it now transmits only as strongly as it needs, more strongly when it is far from your router or a request gets no answer. If its battery cannot keep up when it transmits more strongly than the signal needs, the switch notices and uses less. Taps can also answer faster.
- Carry the Round to another room and it finds the closer Wi-Fi access point by itself: when its signal falls, it looks around within about a minute of you setting it down, and with a weak signal it keeps looking every few minutes.
- After a restart, if its first check-in with the console fails, the switch tries again a minute later instead of an hour later.
- The switch now reports its Wi-Fi signal, how many times it lost the Wi-Fi since it started and why the last time, and how strongly it transmits, including when it had to limit that on battery. You see them in the console, in the switch's details and on the Networks page.

### 0.17.0 — 2026-12-22

- One page can now control two lights, one on each side of the screen. Tap the left side for one light and the right side for the other. Set it up in the console: choose **Left and right** under Controls on the page.
- On those pages, a double tap anywhere acts on both lights, or changes the scene of the whole room or zone. You choose which in the console. Two quick taps close together count as a double tap, also across the middle; quick taps far apart, one on each side, change each light.
- On a Fill page with left and right, each light has its own wave at its own level. Drag up or down on a side to dim only that light. On a Classic page the ring dims both.
- Pages that already had two different lights on tap and double tap change to left and right by themselves after the update: the tap light goes to the left, the double-tap light to the right.
- If the Hue Bridge does not answer, a tap that waited more than 20 seconds is cancelled and the rim turns red, so a light does not change long after you tapped.

### 0.16.1 — 2026-12-22

- On a Fill page, the two waves you see while the switch waits for the Hue Bridge are easier to tell apart: the second wave has a new color in most color themes.

### 0.16.0 — 2026-12-21

- The Round lasts longer on battery: while the screen is dark, it listens to your Wi-Fi less often. Touch the screen to wake it. Taps, dimming and swipes respond as before.

### 0.15.0 — 2026-12-20

- When you swipe to a page, it shows the lights the way the switch last saw them, at once, instead of "Off" for a moment. Until the Hue Bridge confirms, a Fill page shows the light as unsettled water and a Classic page lets the brightness ring pulse; when the Bridge answers, the water calms down and the level glides to the real one. A fast answer shows no animation.
- The first time you open a page, or after a scene, the page waits with shallow, muted water (or a muted ring) instead of showing "Off" or a full level that is not real.
- Turning on a room or zone that you turned off on the switch starts from the brightness it had, and on a Fill page the thin line while it is off now marks that brightness instead of sitting at the bottom.
- The real brightness after a tap now shows sooner.

### 0.14.0 — 2026-12-20

- The Round lasts several times longer on battery. While the screen is dark and nothing is happening, it now sleeps between Wi-Fi checks and stays on your network. Your first touch wakes it at full speed, so taps, dimming and swipes respond as before. Connected to a computer, it works as before.
- If a computer does not find the switch when you plug it in while its screen is dark, touch the screen: it shows up.

### 0.13.0 — 2026-12-17

- The Round lasts much longer on battery. While the screen is dark it saves power on Wi-Fi and runs slower; your first touch wakes it at full speed, so taps, dimming and swipes respond as before. Connected to a computer, it works as before.
- On a page whose dimmer controls a whole room or zone, dimming a room that showed as off now turns it on even when the Hue Bridge is slow to report its state. Sliding back to the brightness you set last turns the lights on again if someone switched them off elsewhere in the meantime.
- With a mesh Wi-Fi, if one access point refuses the switch, it tries another access point of the same network next time, and it waits longer each time before it tries again to move to an access point that refused it. If such a move fails, it goes straight back to the access point it was on.
- If the power fails while you save a Wi-Fi network over USB, the switch keeps the network you saved, and setting up Wi-Fi over USB right after the switch starts keeps your other networks.
- The Wi-Fi network saved before version 0.11.0 is now kept even when its name has unusual characters.
- A correction to the 0.10.0 notes: on the Fill look, the height of your finger sets the brightness even at the sides of the circle, and the light turns off only when you let go in a narrow band at the very bottom of the circle. A tap that turns a page back on brings back the brightness it had before; a tap that recalls a scene uses the scene's brightness.

### 0.12.0 — 2026-12-16

- The Round can now run on a battery. When the battery is at 20% or less, a small battery appears above the page name; it turns red at 10%.
- When the battery is nearly empty, the screen shows "Charge battery" for a few seconds and the switch goes to sleep with the screen dark, to protect the battery. Touch the screen to see the message again. Once you charge it over USB, the switch starts again by itself within about a minute.
- With the switch connected to a computer, it works normally even when the battery is low, so you can set it up or update it. Battery too low and the switch asleep? Plug it into your computer and touch the screen.

### 0.11.0 — 2026-12-08

- The switch can now know up to three Wi-Fi networks for your home: the main one, a second one for a home that needs two, and a backup, such as your phone's hotspot. It keeps the network you set up before this update as the main one.
- When you prepare a new Wi-Fi password in the console, the switch receives it ahead of time and moves to it by itself once you change it on your router, without taking it off the wall. Passwords travel locked to this one switch: the console can never read them.
- With two home networks, the switch joins the one with the better signal, and moves to a much stronger one only while nobody is using it.
- If every home network is down for 3 minutes, the switch joins your backup network, and goes back to a home network as soon as one is available again. A short router restart doesn't send it to the backup.
- Without any network the switch keeps trying for as long as it has power. If it restarts itself after an hour without a network, the screen stays dark until you touch it.

### 0.10.0 — 2026-12-08

- On the Fill look, the height of your finger is now the brightness: near the top is full brightness, near the bottom is the lowest, so one slide takes the light to 100% or 1% from wherever you start, also away from the middle of the circle. When you start to slide, the fill quickly catches up with your finger, then follows it.
- On the Fill look, sliding all the way down to the bottom edge of the circle and letting go turns the light off; "Off" shows while your finger is there, and moving back up in the same slide brings the light back. Just above the edge, the light stays on at its lowest. A tap turns it back on at the brightness it had before.
- On a page whose dimmer controls a whole room or zone, dimming while its lights are off now turns them on at the brightness you chose. Before, the brightness showed for a moment and then the page went back to off.

### 0.9.0 — 2026-12-08

- All text on the screen uses a new, smoother typeface: page names, scenes, the brightness number while you dim, and the screens shown while the switch connects, updates or reports a problem. On the Fill look, page names are larger.
- A Fill page whose tap and double tap turn two different lights on and off now shows the split circle, each half lit by its own light. If you change those actions in the console, the page goes back to the Fill look by itself.

### 0.8.0 — 2026-12-08

- A page can now use the new Fill look, chosen in the console: the whole circle is the switch. Tap anywhere to turn the page on or off, double tap for the second action (for example the next scene), slide up or down anywhere to dim, and swipe left or right to change page. The light fills the circle up to its brightness, with the page and scene names on top.
- While the Hue Bridge is slow to answer, a small light circles the edge of the screen until it does, so you know your tap was taken. If the Bridge doesn't answer, the screen goes back to how it was and the edge turns red for a moment; tap again to retry.
- Taps right after dimming, quick double taps and fast swipes are recognised more reliably.
- If the switch ever stops responding, it now restarts by itself after a few seconds.

### 0.7.0 — 2026-12-07

- The screen responds much faster: changing page takes about a fifth of the time it took before, and the button and ring follow your finger right away.
- Each change now appears all at once. The screen no longer flashes black and builds up piece by piece when you change page, tap or wake it.
- When the screen wakes up, it lights up with the page already drawn instead of showing it being drawn.

### 0.6.5 — 2026-10-01

- Page and scene names on the circle now keep ñ, accents, ü, ç, ¿ and ¡: "Niños" and "Canción" show as written instead of "Ninos" and "Cancion". Capital Á, Í, Ó and Ú still show as the plain capital ("Ángel" shows as "Angel"). Names saved before this update keep their plain letters until the next time you save the switch's pages in the console.
- Letters the circle can't draw, such as Ł, č, ő or ş, now show as the plain letter (for example "Łazienka" shows as "Lazienka") instead of being left out.

### 0.6.4 — 2026-09-29

- Scenes with many lights now show up in the console, so you can pick them for a page. Before, a very large scene was left out of the list.

### 0.6.3 — 2026-09-29

- After a restart, the switch sends its lights, rooms and scenes to the console once instead of twice, so it asks less of the Hue Bridge while starting up.

### 0.6.2 — 2026-09-28

- An update from Switches no longer stops with "not enough memory" when it starts soon after the switch restarted.

### 0.6.1 — 2026-09-28

- An update from Switches is less likely to fail when the Wi-Fi signal drops for a moment during the download.

### 0.6.0 — 2026-09-28

- Later versions can be installed from Switches in the console, without a USB cable. Press Update now, and at its next check-in, once nobody has touched it for a few seconds, the switch shows Updating with the ring filling up, then restarts on the new version. Your pages, Wi-Fi and Hue pairing stay as they are.
- If an update can't finish (for example, the power goes out during it), the switch keeps working on the version it had, Switches shows that the update failed, and it tries again later.

### 0.5.32 — 2026-09-27

- During setup, the list of Wi-Fi networks can now include hidden networks that answer with their name, as on the Simple switch.
- If the screen reports a touch that never ends (the same point, unmoving, for a full minute), the switch now lets it go. Before, it could stop picking up changes from the console until it was restarted. A finger held still on the circle for that long does not count as a tap.

### 0.5.31 — 2026-09-27

- If the switch loses power or runs out of storage while saving new pages or gestures from the console, it now gets them again on its next check-in. Before, it could keep its old ones while the console showed it as up to date.

### 0.5.30 — 2026-09-26

- The Token rejected screen now points to Setup, the console page's current name.

### 0.5.29 — 2026-09-26

- The console shows whether the switch has your latest settings.
- Changes you save in the console reach the switch in about 30 seconds while you are editing it, and within about 5 minutes otherwise, instead of up to an hour.

### 0.5.28 — 2026-09-24

- A quick double tap counts as a double tap instead of a single tap.

### 0.5.27 — 2026-09-23

- Tapping right after the screen wakes, or right after a swipe, changes the lights at once instead of after a few seconds.
- Tapping quickly through a scene list moves to the next scene on every tap, and the new scene's name shows as you tap.
- A toggle does the right thing even if the lights were just changed from the Hue app or another switch.
- If the Bridge or Wi-Fi drops for a while, the switch reconnects by itself. It no longer asks you to press the Bridge button or needs a restart after a short outage.
- If the Bridge really stops accepting the switch, the screen asks you to press the Bridge button and pairs again by itself.
- A rejected console token no longer stops the switch. The lights keep working, and a small red dot at the bottom of the screen shows the token needs replacing in Devices.
- A command that fails makes the ring flash red briefly instead of showing Hue error, so the next tap is not lost.
- Touches near the edge of the button are no longer ignored.

### 0.5.26 — 2026-09-23

- The switch remembers the Wi-Fi network you saved during setup after it restarts, instead of showing No Wi-Fi.

### 0.5.25 — 2026-09-23

- The screen keeps showing Token rejected or No Bridge until the problem is fixed, instead of flickering back.

### 0.5.24 — 2026-09-22

- Pairing with the Bridge no longer fails if the first check right after pairing does not go through.

### 0.5.23 — 2026-09-22

- The switch ignores a console token that is not a real API key.

### 0.5.22 — 2026-09-22

- Devices can read the switch's status, start pairing, and clear its saved settings over USB.

### 0.5.21 — 2026-09-21

- The Wi-Fi network list during setup tries again if the first scan fails.

### 0.5.20 — 2026-09-21

- USB setup responds sooner after the switch starts.

### 0.5.19 — 2026-09-20

- The Wi-Fi network list during setup is more reliable while the switch is starting.

### 0.5.18 — 2026-09-20

- The switch answers a Wi-Fi scan request during setup straight away.

### 0.5.17 — 2026-09-20

- The Wi-Fi network list during setup is no longer empty when the scan is slow.

### 0.5.16 — 2026-09-20

- You can set up the switch from the console over USB: Wi-Fi and the console link are saved on the switch.

### 0.5.15 — 2026-09-20

- Touch and page swipes keep working while the switch checks in with the console, and the dimmer ring follows the lights chosen in the console.

### 0.5.13 — 2026-09-20

- The screen goes fully dark when it sleeps.

### 0.5.12 — 2026-09-20

- Fixed the screen staying lit when it should sleep.

### 0.5.11 — 2026-09-20

- The screen sleeps after a set time without a touch. The first touch only wakes it, so it never changes a light by accident.

### 0.5.10 — 2026-09-20

- After a scene is recalled, the dimmer ring shows the new brightness.

### 0.5.9 — 2026-09-20

- When tap and double tap control two different lights, the disc is split in half to show each one.

### 0.5.8 — 2026-09-20

- The screen keeps responding to touch while a command is on its way to the Bridge.

### 0.5.7 — 2026-09-20

- Restored double tap and dimming behaviour that an earlier build had broken.

### 0.5.0 — 2026-09-20

- Each page belongs to a room or zone, and the dimmer ring controls that group or the page's lights.

### 0.4.2 — 2026-09-20

- More reliable saving of settings and USB connection.

### 0.4.0 — 2026-09-20

- Pages: swipe between rooms, each with its own colours and scene cycling.

### 0.3.0 — 2026-09-20

- The centre button shows whether the lights are on, and the dimmer ring stays in sync with the Hue app.

### 0.2.0 — 2026-09-20

- Brightness ring, a loading screen, and better touch.

### 0.1.0 — 2026-09-20

- First Round switch firmware.

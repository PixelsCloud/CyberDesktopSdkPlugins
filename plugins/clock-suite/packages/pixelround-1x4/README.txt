圆形点阵时钟 4×1 / CyberDesktop C ABI 1, Windows x64 /MT

Light, dark and colorful themes share crisp, proportional dot geometry.
4×1 uses wider 5×7 hour/minute digits and smaller 3×7 seconds at the right.
Only the digit slots carry faint inactive dots; no extended empty matrix.

Second digits use anchored Box2D compound bodies and settle within 180 ms.
Random bursts of 8 to 15 larger particles hit the seconds and remain for 2 seconds.
Disable Seconds physics in settings for a fully still display.
Hidden clocks stop animation; resuming does not replay missed ticks.

Local / UTC / fixed offset time zones, 12/24-hour format, date and weekday.
Includes CyberDesktop SDK and Box2D MIT license notices.

The one-second clock timer stays independent of the temporary animation timer.

An invisible collision-only floor holds particles so consecutive batches can stack.
Each particle fades only near its own two-second expiry; the floor is never drawn.

# Benchmark

Benchmark shows how fast this Mac is. It times the processor, the memory, the system and the disk, and shows each beside our own 12-inch PowerBook G4.

## Measuring {#measuring}

1. Plug this Mac in, and quit your other apps.
2. Open Benchmark from Launchpad.
3. Click **Start** beside **Quick test** or **Full test**. The quick one takes about a minute, the full one about 13.
4. Leave the Mac alone until it's done. Whatever else it does makes the numbers lower.

To end it early, click **Stop**. Nothing is kept then.

For the disk, Benchmark writes a file of its own and deletes it again. It doesn't change your files.

## Reading the result {#result}

Each bar is one test. The line in the middle is the PowerBook. A bar that ends to the right of the line means this Mac is faster at that, to the left that it's slower.

The AltiVec group is about the part of a G4 that works on many numbers at once. Under each of its tests you see how much it helps.

There is no single score. A Mac with a slow disk and a quick processor isn't well described by one number.

To see every test, turn on **Show every test**. These have shorter, technical names.

## Did a change make a difference? {#compare}

1. Measure, then click **Save…**
2. Change something: more memory, another disk, an update.
3. Measure again with the same kind of test.
4. Click **Compare…** and choose the result you saved.

Two results of the same Mac are never quite the same. Benchmark says **faster** or **slower** only when chance is a very unlikely reason. Otherwise it says **no real difference**, or that a test **varies too much to say**.

To be sure of a small difference, measure more than once.

## The road to the graphics chip {#road}

Click **Show** beside **The road to the graphics chip** to see how pictures get from memory to the screen, and how fast the processor, the memory and the graphics chip run.

Click **Start** to measure it. This takes about 20 seconds, with three bars:

- **To the chip:** a picture goes from memory to the graphics chip. The higher this is, the smoother films and web pages can be.
- **Back to memory:** the same picture is read back, as for a screenshot.
- **Within the chip:** the chip moves the picture in its own memory, as for scrolling.

The line in a bar is the most that road can carry. No road is ever quite that fast.

It only measures while its window is in front. With Safe graphics there's nothing to measure, because the processor draws everything. These figures aren't part of a result, and aren't sent.

## Sending a result to G4 Linux {#send}

After each test, Benchmark asks whether you'd like to send the result to us. Results from many Macs show how fast each kind of G4 is, and whether our updates help.

- Nothing is sent unless you click **Send**. Until then Benchmark doesn't contact our website at all.
- Click **Show What's Sent** to see all of it, exactly as it goes out: this Mac's model, processor, memory and graphics, its version of G4 Linux, the figures, and conditions such as heat or battery power.
- Your name, your Mac's name, its serial number and its network address aren't in it, and we don't keep the address it came from with it. So that nobody can flood us, our website counts how many come from one address, in a form it can't be read from, and forgets that within two hours.
- We keep the result, and may show its figures on our website, by model.

To send one later, open it in Benchmark and choose **Send to G4 Linux** from the File menu.

Each result you send gets a number, such as B-2026-12-25-1a2b3c4d. If you'd like it deleted one day, write to us with that number, on the Ideas page of Help Improve G4 Linux. Nothing in the result says that it's yours, so we need the number to find it. This Mac keeps the numbers in `.local/share/g4linux/benchmark/sent.txt` in your home folder.

## Good to know

- A saved result has no name of yours in it, and no serial number.
- In Terminal, `g4-bench` does the same and more. Type `g4-bench help` to see how.

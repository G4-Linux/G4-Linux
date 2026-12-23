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

## Good to know

- Nothing is sent anywhere. A saved result has no name of yours in it, and no serial number.
- In Terminal, `g4-bench` does the same and more. Type `g4-bench help` to see how.

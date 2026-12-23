# Installing and updating

## Get it running

1. Open the [latest release](https://github.com/Verdantaunt/parametric-cad/releases/latest) and download `ParametricCAD.exe`.
2. Put it in a folder you can write to, such as Documents or the Desktop. Don't use `C:\Program Files`: the program can't update itself there.
3. Double-click it.

The first time, Windows may say **Windows protected your PC**. That is because the file isn't signed, which costs money every year. Click **More info**, then **Run anyway**.

There is no installer. To remove the program, delete the exe and the settings folder described below.

## Updates

The program looks for a new version on GitHub when it starts. If there is one, a blue **Update** button shows at the top right.

1. Click **Update**. *Settings > Updates* opens and shows what is new.
2. Click **Download**, then **Restart now**.

You are asked to save first, and the design you had open comes back afterwards. Models and settings are left alone. To look by hand, or to stop it looking at start, use *Settings > Updates* (`Ctrl+,`).

Versions before v1.16.0 can't update themselves. Download a new one by hand once.

## Where things are kept

| What | Where |
| --- | --- |
| Models and projects | `Documents\ParametricCAD` |
| Exported files | You choose. The folder of the model is suggested, and another folder you pick is remembered. |
| Settings, autosave copies, the recent list | `%LOCALAPPDATA%\ParametricCAD` |

**Backup:** copy `Documents\ParametricCAD`. That is everything.

Up to v1.23 the settings files were beside the exe. A newer version moves them the first time it starts.

## Which computers

It is made for Windows and every release is tested on Windows before it goes out. It also builds on Linux, which is how the automatic tests run, but there is no Linux download. See [Building from source](Building-from-source.md).

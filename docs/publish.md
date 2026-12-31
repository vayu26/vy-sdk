# Into the store

An app in the store is found, installed and updated by people on their devices. It is free, and so is putting it there.

## 1. Say what it is

```
./vy publish
```

The first time this makes a directory `store/` in your app's:

| | |
|---|---|
| `about.json` | `summary`: one line, up to 80 bytes. `category`: other, games, tools, music, reading, health, travel, home, learning, art, social, developer. `contact`: how people reach you; **everybody can read it**. Also `website`, `source`, `licence`, if there are any |
| `description.txt` | what it is and does, in plain text, up to 4000 bytes. A line is a paragraph |
| `new.txt` | what is new in this version, up to 1000 bytes. Not for the first |
| `1.png` .. `5.png` | pictures (or `.jpg`), each side 64 to 1024, up to 300 KB. Without any the store takes its own |

Write them and ask again:

```
./vy publish
```

It builds the app, checks it as the store will, and hands it in: a pull request to the repository of all apps, made with
[`gh`](https://cli.github.com), GitHub's own command (`gh auth login`, once). What is in it is the `.wasm` and `store/`; your
source is not. All of it is public from then on, and handing it in means that you agree to the store's
[terms](https://github.com/vayu26/vy-apps/blob/main/TERMS.md): short, and worth reading before the first time.

## 2. What happens then

A new app is looked at by a person: that it does what it says, and asks for no more than it needs. An update goes in by itself when
it asks for no permission it did not have. A person looks again when it asks for more, has another name, or becomes another kind of
app (a keyboard, say).

Before that everything has to hold by itself, and `./vy publish` tells you:

- it is signed, and `./vy check` finds nothing;
- it is no larger than 1 MB, and its version is higher than the one before;
- nobody else's app has its name, and its package is not the system's (`com.vy.*`).

The store opens the app on displays of every size and shape and touches it; one that stops itself is not taken.

## 3. Yours, for good

The first version ties the package to the key you signed it with. Nobody else can publish under it, and neither can you without that
key: **keep a copy of it** (`~/.config/vy/app_signing.key`). There is no way around a lost key but another package.

Devices get native code, which the store makes of your `.wasm`: it is quicker, and the app stays yours, with your name and your key.
What it had stored stays when a user goes from one to the other.

## 4. Taking it back

Ask, by an issue in the repository of all apps. Devices stop offering it; people who have it keep it and are told.

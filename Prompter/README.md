# Likeness Prompter

A single self-contained HTML file (`likeness-prompter.html`) that turns a reference image
into a text description you can paste into the Likeness "Describe" box in-game. It is a
standalone helper - it does not touch Skyrim, does not read your save, and never writes a
preset by itself. It only ever produces text that you review and copy yourself.

This is deliberately **not** a photo-to-face cloning tool. The description it produces is
broad and lossy on purpose ("pale skin, high cheekbones, auburn hair") - see the
disclaimer inside the app itself, and the design spec, section 1.2 for why geometric face
cloning is out of scope for the whole project.

## How to run it

Just open `likeness-prompter.html` in any modern browser (double-click it, or drag it
onto a browser window). No install, no build step.

## Default backend: local Ollama (nothing leaves your machine)

By default the tool points at `http://127.0.0.1:11434/v1/chat/completions` - a local
Ollama server. Install a vision-capable model before using it:

```
ollama pull qwen2.5vl
```

(`qwen2.5vl` is the recommended model - in the author's testing it follows the
phrase-list format and picks up on more detail. `ollama pull llava` is a smaller and
faster alternative, but it tends to answer with a generic bullet list and can drop
details such as hair color.) With the local default, your image is never sent anywhere
outside this machine.

### If Ollama itself will not start

Before the tool can reach Ollama at all, the Ollama server has to be running. If
`ollama pull` fails with `timed out waiting for server to start`, the server never came
up and nothing else here will work yet. Do not judge this by the tray icon - it can look
perfectly normal while the server behind it is failing. Run `ollama serve` in a terminal
and leave the window open: unlike `pull`, it prints the actual reason.

One message is worth spelling out because it reads like nonsense:

```
Error: could not create directory mkdir C:\Users\<you>\.ollama:
Cannot create a file when that file already exists.
```

This is **not** saying Ollama is installed in the wrong place. `C:\Users\<you>\.ollama`
is exactly where it belongs, and if the Ollama app's Settings screen lists that path
under "Model location", that is correct - the field shows where Ollama *intends* to keep
things, not proof that the folder is healthy. What the message says is that Ollama tried
to *create* that folder and Windows refused, because the name is already taken by
something that is not a working directory.

A normal, healthy folder cannot produce this error at all - Ollama would just use it and
carry on. So the message itself is proof that whatever sits at that path is broken, most
often a leftover shortcut/junction whose target no longer exists (common if the models
folder was ever moved to another drive). Find out which with:

```
dir /a "C:\Users\<you>" | findstr ollama
```

- `<JUNCTION>` or `<SYMLINKD>` - a broken link, and the cause. Remove just the link:

  ```
  rmdir "C:\Users\<you>\.ollama"
  ```

  Use `rmdir` on its own - never `rmdir /s`, and never the Explorer delete key. Those can
  follow the link and take the target's contents with them. And weigh one thing first: if
  you moved your models to another drive on purpose, that link may be yours and still
  wanted. Check "Model location" in the Ollama app's Settings; if the target is just an
  external drive that is not plugged in, reconnect it instead of removing anything.

- a byte count - a file with that name, also the cause. Move it aside rather than
  deleting it, so nothing is lost:

  ```
  ren "C:\Users\<you>\.ollama" ollama-broken
  ```

- `<DIR>` - a normal folder. **Do not rename or delete anything.** The directory is fine
  and something else is wrong, most likely permissions on it.

After removing the link or renaming the file, run `ollama serve` again - it recreates the
directory cleanly, at that same path, which is where it belongs.

### If the request fails with a network/CORS error

Ollama restricts which web origins may call it directly from a browser. If you opened
this file straight from disk (a `file://` page) and the request fails, set the
`OLLAMA_ORIGINS` environment variable and restart Ollama:

- Windows: Control Panel -> Edit system environment variables -> New... ->
  variable name `OLLAMA_ORIGINS`, value `*` -> restart the Ollama service/app.

`OLLAMA_ORIGINS=*` allows any page you open in your browser to talk to your local
Ollama - fine for a tool you run yourself on your own machine, but do not leave it set
permanently if you are not comfortable with that. Scoping it to a narrower origin is
possible but out of scope for this short guide; see Ollama's own documentation
(`docs.ollama.com/faq`) if you want to be more restrictive.

## Ollama is not a requirement: LM Studio and friends work too

Ollama is the default because it is the simplest free option to document, but this tool
is not tied to it. It speaks plain OpenAI-compatible chat completions, and the privacy
check that decides whether an endpoint is "local" looks only at the **host, never at the
port** - anything on `127.0.0.1` or `localhost` counts as local on any port, with no
confirmation checkbox and nothing leaving your machine.

So if you already run **LM Studio**, **llama.cpp**'s server, **Jan**, **KoboldCpp**, or
anything else with an OpenAI-compatible endpoint, use that and skip Ollama entirely. It
still has to be a **vision-capable** model - that requirement is about the model, not the
server.

For LM Studio: load a vision model, start its local server from the server/developer tab,
then set the fields in this tool to

```
Endpoint: http://127.0.0.1:1234/v1/chat/completions
Model:    the model id LM Studio shows (for example gemma-3-12b-it)
```

1234 is LM Studio's default port - use whatever port your server actually reports. If the
request fails with a network/CORS error, see the section above: LM Studio has its own
CORS setting, which plays the same role as `OLLAMA_ORIGINS`.

**Type `127.0.0.1` yourself - do not copy the address the server displays.** Local servers
often advertise themselves with your machine's network address instead, something like
`http://192.168.1.20:1234` or `http://172.16.0.2:1234` (LM Studio shows exactly that,
labelled "Reachable at"). Both reach the same server on the same machine, but only
`127.0.0.1` and `localhost` are recognized as local - anything else is treated as an
external endpoint, which makes this tool show the upload confirmation checkbox and refuse
to send until you tick it. That is the privacy rule working as designed, not a bug. Use
`127.0.0.1` and it just goes through.

## Optional: a paid/cloud vision endpoint

The Endpoint/Model/API key fields accept any OpenAI-compatible chat completions
endpoint that supports image input (`image_url` content parts) - for example OpenAI's
own API, or Anthropic's OpenAI-compatibility layer
(`https://api.anthropic.com/v1/chat/completions`, same account/key setup as the Likeness
mod's own paid-API article on the Nexus page). Entering a non-local endpoint requires
you to explicitly check the confirmation box in the tool - the same privacy-gate logic
the Likeness mod itself uses (`plugin-skse/src/Core/LlmCore.cpp`,
`IsLoopbackEndpoint`/`GateEndpoint`), reimplemented here in JavaScript since this tool
runs outside the mod's own process.

**Whether a given cloud endpoint accepts direct browser-side requests (CORS) at all is
outside this project's control and was not verified for every provider** - if a cloud
endpoint refuses the request outright, that is that provider's CORS policy, not a bug in
this tool. The local Ollama path is the one guaranteed to work end to end.

## Privacy

- Local Ollama endpoint (the default): the image and the resulting text never leave
  your machine.
- Any other endpoint: the image is uploaded to that endpoint under its own provider's
  terms - only proceed if you are fine with that, and only after checking the
  confirmation box the tool requires for non-local endpoints.
- The tool itself stores nothing - reload the page and everything (image, result,
  fields except your typed endpoint/model, which the browser may remember as normal
  form input) is gone.

## Distribution

Packaged as an optional file on the Likeness Nexus page (not a separate mod, not part
of the SKSE plugin) - see the decision log for the decision to keep it outside the
mod's own deploy tree (`SKSE/Plugins/`, `PrismaUI/views/`) since it never runs inside
Skyrim.

Author: Awrawra.

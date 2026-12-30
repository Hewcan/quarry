# Privacy policy

Quarry has no telemetry, analytics or accounts, and its developers receive no data from it.
Connection profiles and query history stay on your computer; saved passwords go to the system
keychain.

Quarry connects to other systems only in these cases:

- **Your databases and SSH servers:** the ones you configure.
- **Update check:** a few seconds after starting, packaged builds ask the GitHub API for the latest
  release. The request carries no personal data beyond what any HTTPS request reveals (your IP
  address and a `Quarry-updater` user agent). Updates are downloaded from GitHub only when you accept
  them. Set the `QUARRY_NO_UPDATE_CHECK` environment variable to turn the startup check off.
  See [GitHub's privacy statement](https://docs.github.com/site-policy/privacy-policies/github-general-privacy-statement).
- **AI assistant (optional):** only when you send a request. Quarry runs the Claude Code CLI that you
  installed and signed in to, which sends it to Anthropic: your messages, the query script, table and
  column definitions, the last error message and, depending on your settings, enum values and project
  model names. Result rows are not sent. Literal values in the script can be masked in the settings.
  See [Anthropic's privacy policy](https://www.anthropic.com/legal/privacy).

Mods are third-party code: review them before enabling them.

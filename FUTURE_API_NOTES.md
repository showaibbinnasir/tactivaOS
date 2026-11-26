# Future Express API integration — not active in v2.1

The user requested **no storage for now**, so Tactiva OS v2.1 has **no server upload functionality**. Submit only changes the UI to the graph. USB Serial exports one JSON object marked with `"schema":"tactiva.study.v1"` and `"volatile_session":true`.

The payload contains `session_id` (`TS-XXXXXXXX`), device/firmware, input mode, 50 trial coordinate pairs and distances, category, reaction/relative timestamps, and extra contacts. It contains **no participant name**. The main source of truth in a later research study should be a secure server, not these volatile device samples.

When implementing Express later, use a participant pseudonym / condition schema version, HTTPS/TLS, authentication and request-size limits, idempotent `session_id`, input validation, an explicit acknowledgement **only after database commit**, and offline-first retry semantics. The backend can then generate grouped graphs and download CSV/JSON. Ethics approval and a data handling plan must precede formal participant recruitment.

**Compatibility note:** v2.0.1 used `rainbowtouch.study.v1`, `RT-...` IDs and NVS queue slots. Treat the v2.1 `tactiva.study.v1`, `TS-...` format as a schema change. Never silently combine datasets without recording firmware version and conversion logic.

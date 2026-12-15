# Proposal for MTA maintainers

## Would MTA review an optional versioned polygon evaluator for dense client collision queries?

We have a small proof of concept for a single workload. When a client polygon changes, MTA can evaluate a snapshot of nearby object positions concurrently with its existing ordered contact-list construction. The client still checks live positions and the polygon revision, dispatches every event, and uses its original calculation if the result is not ready. No server configuration or resource changes are required.

The proposed host interface lives in six files under Client/mods/deathmatch/logic. We have separate patch series for release/1.6.0 and master. The host accepts a typed function table from a provider chosen by the build owner. An opt-in launch preference selects off, verification or consumption. With no approved provider there is no execution. We propose an initial private evaluation with the reviewed provider linked by MTA.

### Decisions we need from MTA

1. Would you consider the interface on master, and would a 1.6 backport be in scope? Which code owner should review contact semantics and lifetime?
2. Would you prefer to link the provider into the official build, or could MTA own a separate approved component channel with version negotiation, authentication, revocation and rollback? If the latter is out of scope we can maintain a source contribution. We would never distribute a replacement public client.
3. Can you provide a production-equivalent Full AC test build or run our reviewed candidate internally against an isolated server? Please specify the required evidence, release branch and private reporting channel for any rejection.
4. Is a user-selectable off/verify/enabled preference acceptable, and what supported settings interface should a companion application use? Would an official read-only capability and status indicator be acceptable?
5. If accepted, can we include contract tests in CI, retain V1 for compatible changes, and agree on advance notice for a breaking V2? We can maintain the provider and tests.

### Evidence and scope

Both 32-bit Windows client modules linked locally. Standalone tests exercised the provider via a linked library and a separate test DLL. The patched manager method compiled against entity doubles on each branch and preserved the ordered callback results in the test cases. The new interface has no live multiplayer, Full AC, or performance result yet. A previous in-client implementation motivated this work. Its timings do not establish the performance of this candidate.

We request review of the smallest supported experiment first. No integrity exemption, server whitelist, proprietary source or changes to enforcement are requested.

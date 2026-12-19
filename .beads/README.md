# Beads - AI-Native Issue Tracking

Welcome to Beads! This repository uses **Beads** for issue tracking - a modern, AI-native tool designed to live directly in your codebase alongside your code.

## What is Beads?

Beads is issue tracking that lives in your repo, making it perfect for AI coding agents and developers who want their issues close to their code. No web UI required - everything works through the CLI and integrates seamlessly with git.

**Learn more:** [github.com/steveyegge/beads](https://github.com/steveyegge/beads)

## Quick Start

### Essential Commands

```bash
# Create new issues
bd create "Add user authentication"

# View all issues
bd list

# View issue details
bd show <issue-id>

# Update issue status
bd update <issue-id> --status in_progress
bd close <issue-id>

# Export the latest edits and stage the issue snapshot for the feature PR
bd export -o .beads/issues.jsonl
git add .beads/issues.jsonl
```

### Working with Issues

XBoing uses Beads 1.4.0 with a local embedded Dolt database. There is no
Dolt remote. Git tracks the issue export. Automatic export is enabled,
but automatic staging is off. Export explicitly before committing, review
the staged changes and push them through the normal PR workflow.

For a machine with an older store, back up the entire `.beads/` directory
before upgrading. Schema migration is one-way. Coordinate the upgrade with
all users of that store before running `bd migrate schema`. The tracked
issue export alone cannot restore the database history or private memories.

After regenerating the five hooks, check the Perl timeout fallback. XBoing
handles the timeout inside Perl so a child exiting 142 still fails the hook.
The stock Beads 1.4.0 installer can overwrite this local correction.
Run `python3 -B tests/test_beads_hooks.py` to check all five scripts.

## Why Beads?

✨ **AI-Native Design**
- Built specifically for AI-assisted development workflows
- CLI-first interface works seamlessly with AI coding agents
- No context switching to web UIs

🚀 **Developer Focused**
- Issues live in your repo, right next to your code
- Works offline; share the issue export through Git
- Fast, lightweight, and stays out of your way

🔧 **Git Integration**
- Git hooks support exporting issue changes
- Branch-aware issue tracking
- Intelligent JSONL merge resolution

## Get Started with Beads

Try Beads in your own projects:

```bash
# Install Beads
curl -sSL https://raw.githubusercontent.com/steveyegge/beads/main/scripts/install.sh | bash

# Initialize in your repo
bd init

# Create your first issue
bd create "Try out Beads"
```

## Learn More

- **Documentation**: [github.com/steveyegge/beads/docs](https://github.com/steveyegge/beads/tree/main/docs)
- **Quick Start Guide**: Run `bd quickstart`
- **Examples**: [github.com/steveyegge/beads/examples](https://github.com/steveyegge/beads/tree/main/examples)

---

*Beads: Issue tracking that moves at the speed of thought* ⚡

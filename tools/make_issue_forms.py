#!/usr/bin/env python3
"""Writes the GitHub issue forms (.github/ISSUE_TEMPLATE) with the plugin list from catalog.json.
Run after build_catalog.py (it calls this itself)."""
import json, os
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEVICES = ['MPC Live III', 'MPC Live II', 'MPC Live', 'MPC One+', 'MPC One', 'MPC X SE', 'MPC X', 'MPC Key 37', 'MPC Key 61',
           'MPC Sample', 'Force', 'MPC desktop software (Windows)', 'MPC desktop software (Mac)', 'Windows computer (DAW plugin)',
           'Android phone or tablet', 'Other / not on an MPC']


def opts(items, pad=8):
    return '\n'.join(' ' * pad + '- ' + json.dumps(x) for x in items)


def main():
    cat = json.load(open(os.path.join(ROOT, 'catalog.json')))
    names = [p['name'] for p in cat['plugins']] + ['The Plugin Store app', 'Something else']
    d = os.path.join(ROOT, '.github', 'ISSUE_TEMPLATE'); os.makedirs(d, exist_ok=True)
    plugin_dd = f'''  - type: dropdown
    id: plugin
    attributes:
      label: Plugin
      options:
{opts(names)}
    validations:
      required: true
'''
    open(os.path.join(d, 'bug_report.yml'), 'w').write(f'''name: "🐞 Bug report"
description: Something in an ECHOSCAPE plugin or the Plugin Store isn't working
title: "[Bug] "
labels: ["bug"]
body:
  - type: markdown
    attributes:
      value: "Thanks for taking the time! The more detail, the faster it gets fixed. Screenshots or a short video of the MPC screen help a lot."
{plugin_dd}  - type: input
    id: version
    attributes:
      label: Plugin version
      placeholder: "e.g. 2.0.0 (the Plugin Store shows it under On my drive)"
  - type: dropdown
    id: device
    attributes:
      label: Device
      options:
{opts(DEVICES)}
    validations:
      required: true
  - type: input
    id: os
    attributes:
      label: MPC OS / software version
      placeholder: "e.g. 3.10.2"
  - type: textarea
    id: what
    attributes:
      label: What happened?
      description: What did you expect, and what happened instead?
    validations:
      required: true
  - type: textarea
    id: steps
    attributes:
      label: Steps to make it happen again
      placeholder: "1. Load the plugin on a track\\n2. Press pad 1\\n3. ..."
  - type: textarea
    id: extra
    attributes:
      label: Anything else (system info, screenshots, project files)
''')
    open(os.path.join(d, 'feedback.yml'), 'w').write(f'''name: "💬 Feedback"
description: Tell ECHOSCAPE what you think about a plugin
title: "[Feedback] "
labels: ["feedback"]
body:
{plugin_dd}  - type: textarea
    id: what
    attributes:
      label: Your feedback
      description: What do you love, what feels off, how do you use it?
    validations:
      required: true
  - type: input
    id: device
    attributes:
      label: Device (optional)
      placeholder: "e.g. MPC Live III"
''')
    open(os.path.join(d, 'idea.yml'), 'w').write(f'''name: "✨ Idea / feature request"
description: Suggest a feature or a new plugin
title: "[Idea] "
labels: ["idea"]
body:
  - type: dropdown
    id: plugin
    attributes:
      label: For which plugin?
      options:
{opts(names + ['A brand-new plugin'])}
    validations:
      required: true
  - type: textarea
    id: what
    attributes:
      label: Your idea
      description: What should it do? Any plugin, sound or song it reminds you of?
    validations:
      required: true
''')
    s = cat.get('store', {})
    open(os.path.join(d, 'config.yml'), 'w').write(f'''blank_issues_enabled: true
contact_links:
  - name: "No GitHub account? Email ECHOSCAPE"
    url: mailto:{s.get('feedbackEmail', 'ThumperMusic86@gmail.com')}
    about: Send feedback, ideas or a bug report by email ({s.get('feedbackEmail', 'ThumperMusic86@gmail.com')}).
  - name: "Message ECHOSCAPE on Ko-fi"
    url: {s.get('kofi', 'https://ko-fi.com/jamiestarrmusic')}
    about: Send a message or a tip on Ko-fi.
  - name: thumpermusic.us
    url: {s.get('website', 'https://www.thumpermusic.us/')}
    about: Website, music and contact.
''')
    print('issue forms:', len(names), 'plugins listed')


if __name__ == '__main__':
    main()

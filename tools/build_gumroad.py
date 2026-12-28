"""Write gumroad.json: every plugin that is live on Gumroad, newest first.

The plugin page on thumpermusic.us reads this file. Products are matched to
catalog.json by the part of the Gumroad name before " - "; anything that is not
a plugin in the catalog (sample packs, for example) is left out.

Usage: python3 tools/build_gumroad.py
"""
import html
import json
import os
import re
import sys
import urllib.parse
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STORE = 'https://thumpertrax.gumroad.com'
SELLER = '6323573920375'
# Chop Lab's screenshots show the web app, not the MPC, so its tile stands in.
USE_TILE = {'chop-lab'}


def get(url):
    request = urllib.request.Request(url, headers={'User-Agent': 'Mozilla/5.0'})
    with urllib.request.urlopen(request, timeout=30) as response:
        return response.read().decode()


def products():
    """All products on the Gumroad profile, in the store's own order."""
    page = get(STORE + '/').replace('&quot;', '"')
    section = re.search(r'"sections":\[\{"id":"([^"]+)"', page)
    if not section:
        sys.exit('No product section found on the Gumroad profile page.')
    found = []
    while True:
        query = urllib.parse.urlencode({'user_id': SELLER, 'section_id': section[1],
                                        'from': len(found) + 1, 'size': 50})
        data = json.loads(get(f'{STORE}/products/search?{query}'))
        found += data['products']
        if len(found) >= data['total'] or not data['products']:
            return found


def intro(product):
    """The first paragraph of the Gumroad page, as plain text."""
    page = json.loads(get(f"{STORE}/l/{product['permalink']}.json"))
    first = re.search(r'<p>(.*?)</p>', page['description_html'], re.S)
    return html.unescape(re.sub(r'<[^>]+>', '', first[1])).strip() if first else ''


def price(product):
    amount = product['price_cents'] / 100
    text = f'${amount:.2f}'.replace('.00', '')
    return f'Pay what you want, from {text}' if product['is_pay_what_you_want'] else text


def main():
    with open(os.path.join(ROOT, 'catalog.json'), encoding='utf-8') as f:
        catalog = {p['name'].lower(): p for p in json.load(f)['plugins']}
    out = []
    for product in products():
        plugin = catalog.get(product['name'].split(' - ')[0].strip().lower())
        if not plugin or not plugin.get('images'):
            print('Left out:', product['name'])
            continue
        out.append({'name': plugin['name'], 'summary': intro(product) or plugin['summary'],
                    'url': f"{STORE}/l/{product['permalink']}", 'price': price(product),
                    'tile': plugin['tile'], 'shot': plugin['tile'] if plugin['id'] in USE_TILE else plugin['images'][0]})
    if not out:
        sys.exit('Gumroad returned no plugins, so gumroad.json was left alone.')
    out.reverse()  # the store lists the oldest first
    with open(os.path.join(ROOT, 'gumroad.json'), 'w', encoding='utf-8') as f:
        json.dump({'plugins': out}, f, indent=1, ensure_ascii=False)
        f.write('\n')
    print(len(out), 'plugins written')


if __name__ == '__main__':
    main()

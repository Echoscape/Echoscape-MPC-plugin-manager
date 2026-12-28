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
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STORE = 'https://thumpertrax.gumroad.com'
# Chop Lab's screenshots show the web app, not the MPC, so its tile stands in.
USE_TILE = {'chop-lab'}


def get(url):
    request = urllib.request.Request(url, headers={'User-Agent': 'Mozilla/5.0'})
    with urllib.request.urlopen(request, timeout=30) as response:
        return response.read().decode()


def products():
    """The product page of everything on the Gumroad store, newest first."""
    found, total = [], 1
    while len(found) < total:
        data = json.loads(get(f'{STORE}/landing/products?offset={len(found)}&limit=100'))
        if not data.get('success') or not data['products']:
            sys.exit('Gumroad did not return the full product list, so gumroad.json was left alone.')
        found += data['products']
        total = data['products_total']
    return [json.loads(get(p['url'].split('?')[0] + '.json')) for p in found]


def intro(product):
    """The first paragraph of the Gumroad page, as plain text."""
    first = re.search(r'<p>(.*?)</p>', product['description_html'], re.S)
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
    with open(os.path.join(ROOT, 'gumroad.json'), 'w', encoding='utf-8') as f:
        json.dump({'plugins': out}, f, indent=1, ensure_ascii=False)
        f.write('\n')
    print(len(out), 'plugins written')


if __name__ == '__main__':
    main()

#!/bin/sh
# copia o site de trabalho (STAGE37_SITE, em local.env) para docs/, que e a pasta que o GitHub Pages serve
set -e
cd "$(dirname "$0")/../.."
[ -f local.env ] && . ./local.env
[ -n "$STAGE37_SITE" ] || { echo "sem STAGE37_SITE: o site ja e a pasta docs/"; exit 0; }
mkdir -p docs/fw
cp "$STAGE37_SITE"/*.html "$STAGE37_SITE"/*.js "$STAGE37_SITE"/*.md "$STAGE37_SITE"/*.txt docs/
cp -r "$STAGE37_SITE"/fw/* docs/fw/
touch docs/.nojekyll
ls docs docs/fw

#!/bin/sh
# Produce a self-contained file for machines disconnected from the internet.
set -eu
printf '%s\n' '<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">'
echo "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; object-src 'none'; base-uri 'none'; form-action 'none'; script-src data: 'unsafe-inline'; style-src 'unsafe-inline'; img-src data:; connect-src data:\">"
echo '<title>Rigboop · Local studio</title><style>'
sed '1s/^@font-face{[^}]*}//' site.css
cat lab.css robot.css
echo '</style><script type="importmap">{"imports":{'
for module in three bvh urdf robot-view contacts inspection robot; do
  [ "$module" = three ] || printf ','
  printf '"rigboop/%s.js":"data:text/javascript;base64,' "$module"
  sed -E "s@from[ ]*['\"]\./([^'\"]+\.js)['\"]@from 'rigboop/\1'@g;s@/workcell\.urdf@data:application/octet-stream;base64,$(base64 -w0 workcell.urdf)@g" "$module.js" | base64 -w0
  printf '"'
done
echo '}}</script></head>'
sed -n '/<body>/,/<\/main>/p' robot.html | sed "s@.*<body>@<body>@;s@href=\"/\"@href=\"https://rigboop.vercel.app/\"@g;s@href=\"/playground\"@href=\"https://rigboop.vercel.app/playground\"@g;s@href=\"/#install\"@href=\"https://rigboop.vercel.app/#install\"@g;s@/mark.svg@data:image/svg+xml;base64,$(base64 -w0 mark.svg)@g;s@href=\"/workcell.urdf\" download@href=\"data:application/octet-stream;base64,$(base64 -w0 workcell.urdf)\" download=\"workcell.urdf\"@"
echo '<script type="module">import "rigboop/robot.js"</script></body></html>'

#!/bin/bash
# sign-windows.sh <files>: signs Windows programs, so Windows can tell who made them. Azure's signing service does it:
# it needs AZURE_TENANT_ID, AZURE_CLIENT_ID and AZURE_CLIENT_SECRET, AZURE_SIGN_PROFILE (account/certificate profile),
# curl and Java.
set -e
jar=/tmp/jsign-7.5.jar
if [ ! -f "$jar" ]; then
    curl -sSfL -o "$jar.new" https://github.com/ebourg/jsign/releases/download/7.5/jsign-7.5.jar
    echo "602a51c3545a6dc4fb99bd2ea7152b26d1345916d0c93ddfbd5936cb735af91c  $jar.new" | sha256sum -c --quiet
    mv "$jar.new" "$jar"
fi
token=/tmp/azure-sign-token # good for an hour
if [ ! -s "$token" ] || [ -n "$(find "$token" -mmin +30)" ]; then
    (umask 077; curl -sSf "https://login.microsoftonline.com/$AZURE_TENANT_ID/oauth2/v2.0/token" \
        --data-urlencode "client_id=$AZURE_CLIENT_ID" --data-urlencode "client_secret@"<(printf %s "$AZURE_CLIENT_SECRET") \
        -d scope=https://codesigning.azure.net/.default -d grant_type=client_credentials |
        sed -n 's/.*"access_token" *: *"\([^"]*\)".*/\1/p' | tr -d '\n' > "$token")
    [ -s "$token" ] || { echo "no signing token from Azure"; exit 1; }
fi
# The certificates only last days: the timestamp is what keeps a signature good
java -jar "$jar" --storetype TRUSTEDSIGNING --keystore https://eus.codesigning.azure.net --storepass "file:$token" \
    --alias "$AZURE_SIGN_PROFILE" --tsaurl http://timestamp.acs.microsoft.com --tsmode RFC3161 --replace \
    --name "Descent Warpdrive" --url https://github.com/blackf0rk/descent-warpdrive "$@"

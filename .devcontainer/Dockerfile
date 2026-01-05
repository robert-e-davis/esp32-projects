ARG DOCKER_TAG=release-v5.5

FROM espressif/idf:${DOCKER_TAG}

RUN apt-get update -y && apt-get install udev -y

RUN apt-get install -y python3-pip

# Install Node.js 20 (required for gemini-cli)
RUN apt-get install -y curl && \
     curl -fsSL https://deb.nodesource.com/setup_20.x | bash - && \
     apt-get install -y nodejs


# Install Gemini CLI globally
RUN npm install -g @google/gemini-cli

RUN echo "source /opt/esp/idf/export.sh > /dev/null 2>&1" >> ~/.bashrc

ENTRYPOINT [ "/opt/esp/entrypoint.sh" ]

CMD ["/bin/bash", "-c"]